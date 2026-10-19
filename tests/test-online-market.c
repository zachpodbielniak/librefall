/*
 * test-online-market.c - player trade and the auction houses on a local
 *                        test realm (M18, U18.1)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hermetic, like test-online-server.c: every test generates its own
 * certificate, runs an LfServer on 127.0.0.1 with a free port and a store
 * in a temporary directory, and connects registered players through
 * LfOnlineClient and LfOnlineMarket in the same process.  The market's
 * clock is the test's, so lots expire on demand.
 *
 * What is checked:
 *   - the purse: deposits, withdrawals, refusals, guests closed;
 *   - direct trade: invite, accept, offers and gold, confirmations
 *     withdrawn by any change, the atomic swap, collecting the goods;
 *     cancel, far away, self, busy; escrow on disconnect;
 *   - auctions: listing with a deposit, bids refunding the outbid, the
 *     buyout, the seller's proceeds after the cut, the history;
 *     expiry with and without a bid; cancel;
 *   - regional and realm houses kept apart, with their own cuts;
 *   - search: filters by text, tier, slot and price, sorting, pages;
 *   - abuse: listing limits, price bounds, self-bids, short purses, the
 *     request rate, quest items and gold stacks, malformed items;
 *   - start-up reconciliation of a listing written but never opened and
 *     of trade escrow left by a crash; the steps a crash repeats (a sold
 *     lot, a committed trade) never doubling a delivery;
 *   - intents: a deposit, withdrawal or listing carried out once per
 *     intent, request ids no operation ids; RESOLVE after answers lost
 *     to a server restart; concurrent bids and buyouts on one lot;
 *   - the item rules against real templates; the wire's validation of
 *     the new opcodes; deposit and cut arithmetic.
 */

#include <librefall.h>
#include <libregnum.h>

#include <string.h>
#include <glib/gstdio.h>

#include "fixtures/lf-test-items.h"

#define PASSWORD "correct horse battery staple"
#define ROOM "exterior:100,200"

typedef struct {
	gchar          *dir;
	gchar          *cert;
	gchar          *key;
	gchar          *store;
	LfServerConfig *config;
	LfServer       *server;
	GPtrArray      *players;   /* Player* */
	gint64          now;       /* the market clock */
} Realm;

typedef struct {
	Realm          *realm;
	gchar          *account;
	LfOnlineClient *client;
	LfOnlineMarket *market;
	GHashTable     *replies;   /* request id -> GVariant "(uu@a{sv})" */
	GPtrArray      *notices;   /* GVariant a{sv} bodies of pushed notices */
	guint           trade_changes;
} Player;

typedef gboolean (*Condition) (gpointer data);

static gint64
test_clock(gpointer user_data)
{
	return ((Realm *)user_data)->now;
}

static void
realm_iterate(Realm *realm)
{
	guint i;

	g_main_context_iteration(NULL, FALSE);
	for (i = 0; i < realm->players->len; i++)
		lf_online_client_iterate(((Player *)g_ptr_array_index(realm->players, i))->client);
	if (realm->server != NULL)
		lf_server_iterate(realm->server);
}

static gboolean
run_until(
	Realm     *realm,
	Condition  condition,
	gpointer   data,
	gdouble    seconds
){
	gint64 deadline;

	deadline = g_get_monotonic_time() + (gint64)(seconds * G_USEC_PER_SEC);
	while (!condition(data)) {
		if (g_get_monotonic_time() > deadline)
			return FALSE;
		realm_iterate(realm);
		g_usleep(500);
	}
	return TRUE;
}

static void
player_free(gpointer data)
{
	Player *player;

	player = (Player *)data;
	lf_online_client_disconnect(player->client);
	g_clear_object(&player->market);
	g_clear_object(&player->client);
	g_hash_table_unref(player->replies);
	g_ptr_array_unref(player->notices);
	g_free(player->account);
	g_free(player);
}

static void
start_server(Realm *realm)
{
	g_autoptr(GError) error = NULL;

	realm->server = lf_server_new(realm->config, &error);
	g_assert_no_error(error);
	lf_server_market_set_clock(lf_server_get_market(realm->server), test_clock, realm, NULL);
	g_assert_true(lf_server_start(realm->server, &error));
	g_assert_no_error(error);
}

static void
stop_server(Realm *realm)
{
	lf_server_stop(realm->server);
	g_clear_object(&realm->server);
	while (g_main_context_pending(NULL))
		g_main_context_iteration(NULL, FALSE);
}

/* the realm's configuration, without starting it */
static gboolean
realm_configure(
	Realm              *realm,
	const gchar *const *settings
){
	g_autoptr(GError) error = NULL;
	guint i;

	memset(realm, 0, sizeof(*realm));
	realm->now = 1800000000;
	realm->dir = g_dir_make_tmp("lf-market-XXXXXX", &error);
	g_assert_no_error(error);
	realm->players = g_ptr_array_new_with_free_func(player_free);
	realm->cert = g_build_filename(realm->dir, "cert.pem", NULL);
	realm->key = g_build_filename(realm->dir, "key.pem", NULL);
	if (!lf_online_tls_generate_self_signed("localhost", 2, realm->cert, realm->key, &error)) {
		g_assert_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED);
		g_test_skip("built without GnuTLS: no test certificate");
		return FALSE;
	}
	realm->store = g_build_filename(realm->dir, "realm.db", NULL);
	realm->config = lf_server_config_new();
	g_object_set(realm->config, "bind", "127.0.0.1", "port", 0u, "store", realm->store,
	             "tls-certificate", realm->cert, "tls-key", realm->key, "realm-name", "Market Realm",
	             "auth-burst", 100u, "auth-rate", 100.0, "market-burst", 1000u, "market-rate", 1000.0,
	             NULL);
	for (i = 0; settings != NULL && settings[i] != NULL; i += 2) {
		lf_server_config_set_from_string(realm->config, settings[i], settings[i + 1], &error);
		g_assert_no_error(error);
	}
	return TRUE;
}

static gboolean
realm_setup(
	Realm              *realm,
	const gchar *const *settings
){
	if (!realm_configure(realm, settings))
		return FALSE;
	start_server(realm);
	return TRUE;
}

static void
realm_teardown(Realm *realm)
{
	if (realm->players != NULL)
		g_ptr_array_unref(realm->players);
	if (realm->server != NULL)
		stop_server(realm);
	while (g_main_context_pending(NULL))
		g_main_context_iteration(NULL, FALSE);
	g_clear_object(&realm->config);
	if (realm->dir != NULL) {
		g_autoptr(GDir) dir = NULL;
		const gchar *name;

		dir = g_dir_open(realm->dir, 0, NULL);
		while (dir != NULL && (name = g_dir_read_name(dir)) != NULL) {
			g_autofree gchar *path = g_build_filename(realm->dir, name, NULL);

			g_unlink(path);
		}
		g_rmdir(realm->dir);
	}
	g_free(realm->dir);
	g_free(realm->cert);
	g_free(realm->key);
	g_free(realm->store);
}

static void
on_reply(
	LfOnlineMarket *market,
	guint64         request,
	gint            action,
	gint            status,
	GVariant       *body,
	gpointer        user_data
){
	Player *player;

	(void)market;
	player = (Player *)user_data;
	if (request == 0) {
		g_ptr_array_add(player->notices, g_variant_ref(body));
		return;
	}
	g_hash_table_replace(player->replies, g_memdup2(&request, sizeof(request)),
	                     g_variant_ref_sink(g_variant_new("(uu@a{sv})", (guint32)action,
	                                                      (guint32)status, body)));
}

static void
on_trade(
	LfOnlineMarket *market,
	gpointer        user_data
){
	(void)market;
	((Player *)user_data)->trade_changes++;
}

static gboolean
is_settled(gpointer data)
{
	LfOnlineState state;

	state = lf_online_client_get_state(LF_ONLINE_CLIENT(data));
	return state == LF_ONLINE_STATE_ONLINE || state == LF_ONLINE_STATE_REFUSED ||
	       state == LF_ONLINE_STATE_FAILED;
}

/* a player: registered (or logged in again, or a guest), online, in ROOM at @x */
static Player *
player_join(
	Realm        *realm,
	LfOnlineMode  mode,
	const gchar  *account,
	const gchar  *name,
	gdouble       x
){
	g_autoptr(GError) error = NULL;
	Player *player;

	player = g_new0(Player, 1);
	player->realm = realm;
	player->replies = g_hash_table_new_full(g_int64_hash, g_int64_equal, g_free,
	                                        (GDestroyNotify)g_variant_unref);
	player->notices = g_ptr_array_new_with_free_func((GDestroyNotify)g_variant_unref);
	player->client = lf_online_client_new();
	g_assert_true(lf_online_client_set_trust_file(player->client, realm->cert, &error));
	g_assert_no_error(error);
	player->market = lf_online_market_new(player->client);
	g_signal_connect(player->market, "reply", G_CALLBACK(on_reply), player);
	g_signal_connect(player->market, "trade-changed", G_CALLBACK(on_trade), player);
	g_ptr_array_add(realm->players, player);

	g_assert_true(lf_online_client_connect(player->client, "localhost",
	                                       lf_server_get_port(realm->server), mode, account,
	                                       mode == LF_ONLINE_MODE_GUEST ? "" : PASSWORD, name, NULL));
	g_assert_true(run_until(realm, is_settled, player->client, 30.0));
	g_assert_cmpint(lf_online_client_get_state(player->client), ==, LF_ONLINE_STATE_ONLINE);
	player->account = g_strdup(lf_online_client_get_account(player->client));
	g_assert_true(lf_online_client_enter(player->client, ROOM, x, 0.0, 10.0, 0.0));
	return player;
}

static Player *
player_new(
	Realm       *realm,
	const gchar *account,
	const gchar *name,
	gdouble      x
){
	return player_join(realm, LF_ONLINE_MODE_REGISTER, account, name, x);
}

static gboolean
players_in_room(gpointer data)
{
	Realm *realm;
	guint i;

	realm = (Realm *)data;
	for (i = 0; i < realm->players->len; i++) {
		Player *player;

		player = (Player *)g_ptr_array_index(realm->players, i);
		if (lf_online_client_get_state(player->client) == LF_ONLINE_STATE_ONLINE &&
		    g_strcmp0(lf_server_get_player_room(realm->server, player->account), ROOM) != 0)
			return FALSE;
	}
	return TRUE;
}

static void
wait_room(Realm *realm)
{
	g_assert_true(run_until(realm, players_in_room, realm, 10.0));
}

typedef struct {
	Player  *player;
	guint64  request;
} Pending;

static gboolean
replied(gpointer data)
{
	Pending *pending;

	pending = (Pending *)data;
	return g_hash_table_contains(pending->player->replies, &pending->request);
}

/* waits for the reply to @request; returns its status, the body in @body */
static LfMarketStatus
answer(
	Player    *player,
	guint64    request,
	GVariant **body
){
	Pending pending;
	GVariant *reply;
	guint32 action;
	guint32 status;

	g_assert_cmpuint(request, !=, 0);
	pending.player = player;
	pending.request = request;
	g_assert_true(run_until(player->realm, replied, &pending, 10.0));
	reply = (GVariant *)g_hash_table_lookup(player->replies, &request);
	g_variant_get(reply, "(uu@a{sv})", &action, &status, body);
	return (LfMarketStatus)status;
}

static LfMarketStatus
ask(
	Player         *player,
	LfMarketAction  action,
	GVariant       *args,
	GVariant      **body
){
	return answer(player, lf_online_market_request(player->market, action, args), body);
}

static gint64
purse(Player *player)
{
	g_autoptr(GVariant) body = NULL;
	gint64 coins;

	g_assert_cmpint(ask(player, LF_MARKET_ACTION_PURSE, NULL, &body), ==, LF_MARKET_STATUS_OK);
	g_assert_true(g_variant_lookup(body, "coins", "x", &coins));
	return coins;
}

static void
deposit(
	Player *player,
	gint64  coins
){
	g_assert_cmpint(answer(player, lf_online_market_coins_request(player->market,
	                       LF_MARKET_ACTION_DEPOSIT, coins, NULL), NULL), ==, LF_MARKET_STATUS_OK);
}

/* the mailbox entries */
static GVariant *
mailbox(Player *player)
{
	GVariant *body;
	GVariant *entries;

	g_assert_cmpint(ask(player, LF_MARKET_ACTION_MAILBOX, NULL, &body), ==, LF_MARKET_STATUS_OK);
	entries = g_variant_lookup_value(body, "entries", G_VARIANT_TYPE("aa{sv}"));
	g_variant_unref(body);
	g_assert_nonnull(entries);
	return entries;
}

/* the first entry of @kind, its id in @id; FALSE when there is none */
static gboolean
find_entry(
	GVariant             *entries,
	LfMarketDeliveryKind  kind,
	guint64              *id,
	gchar               **name
){
	GVariantIter iter;
	GVariant *entry;

	g_variant_iter_init(&iter, entries);
	while ((entry = g_variant_iter_next_value(&iter)) != NULL) {
		guint32 found;
		gboolean match;

		g_assert_true(g_variant_lookup(entry, "kind", "u", &found));
		match = found == (guint32)kind;
		if (match) {
			g_assert_true(g_variant_lookup(entry, "id", "t", id));
			if (name != NULL)
				g_assert_true(g_variant_lookup(entry, "name", "s", name));
		}
		g_variant_unref(entry);
		if (match)
			return TRUE;
	}
	return FALSE;
}

/* a structurally valid item state (no templates on the test server) */
static GVariant *
item_state(
	guint64      uid,
	gint         group,
	gint         group_index,
	gint         value,
	const gchar *tier
){
	GVariantDict dict;

	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "uid", "t", uid);
	g_variant_dict_insert(&dict, "template", "i", (gint32)(group * 10 + group_index));
	g_variant_dict_insert(&dict, "group", "i", (gint32)group);
	g_variant_dict_insert(&dict, "group-index", "i", (gint32)group_index);
	g_variant_dict_insert(&dict, "material", "i", (gint32)0);
	g_variant_dict_insert(&dict, "condition", "i", (gint32)100);
	g_variant_dict_insert(&dict, "max-condition", "i", (gint32)100);
	g_variant_dict_insert(&dict, "stack", "i", (gint32)1);
	g_variant_dict_insert(&dict, "dye", "i", (gint32)0);
	g_variant_dict_insert(&dict, "variant", "i", (gint32)0);
	g_variant_dict_insert(&dict, "message", "i", (gint32)0);
	g_variant_dict_insert(&dict, "value", "i", (gint32)value);
	g_variant_dict_insert(&dict, "weight", "d", 1.0);
	g_variant_dict_insert(&dict, "archive", "i", (gint32)0);
	g_variant_dict_insert(&dict, "record", "i", (gint32)0);
	g_variant_dict_insert_value(&dict, "enchantments", g_variant_new_array(G_VARIANT_TYPE("(ii)"), NULL, 0));
	if (tier != NULL) {
		GVariantDict gear;

		g_variant_dict_init(&gear, NULL);
		g_variant_dict_insert(&gear, "tier", "s", tier);
		g_variant_dict_insert_value(&dict, "gear", g_variant_dict_end(&gear));
	}
	return g_variant_ref_sink(g_variant_dict_end(&dict));
}

/* lists an item; returns the status, the lot id in @lot */
static LfMarketStatus
sell(
	Player       *player,
	const gchar  *house,
	GVariant     *state,
	const gchar  *name,
	const gchar  *slot,
	gint64        minimum,
	gint64        buyout,
	gchar       **lot
){
	g_autoptr(GVariant) body = NULL;
	LfMarketStatus status;

	status = answer(player, lf_online_market_sell(player->market, house, state, name, slot, minimum,
	                                              buyout, LF_MARKET_DURATION_SHORT, NULL), &body);
	if (lot != NULL) {
		*lot = NULL;
		if (status == LF_MARKET_STATUS_OK)
			g_assert_true(g_variant_lookup(body, "lot", "s", lot));
	}
	return status;
}

static LfMarketStatus
bid(
	Player      *player,
	const gchar *house,
	const gchar *lot,
	gint64       amount
){
	return answer(player, lf_online_market_bid(player->market, house, lot, amount), NULL);
}

/* --- trades --- */

typedef struct {
	Player       *player;
	LfTradeState  state;
	guint         changes;
} TradeWait;

static gboolean
trade_is(gpointer data)
{
	TradeWait *wait;

	wait = (TradeWait *)data;
	return wait->player->trade_changes > wait->changes &&
	       lf_online_market_get_trade_state(wait->player->market) == wait->state;
}

/* sends a trade action and waits for @player's next state to be @state */
static void
trade(
	Player        *player,
	LfTradeAction  action,
	const gchar   *target,
	gint64         number,
	GVariant      *item,
	LfTradeState   state
){
	TradeWait wait;

	wait.player = player;
	wait.state = state;
	wait.changes = player->trade_changes;
	g_assert_true(lf_online_market_trade(player->market, action, target, number, item));
	g_assert_true(run_until(player->realm, trade_is, &wait, 10.0));
}

typedef struct {
	Player *a;
	guint   a_changes;
	Player *b;
	guint   b_changes;
} BothWait;

static gboolean
both_changed(gpointer data)
{
	BothWait *wait;

	wait = (BothWait *)data;
	return wait->a->trade_changes > wait->a_changes && wait->b->trade_changes > wait->b_changes;
}

/* sends a trade action both sides hear about and waits for both */
static void
trade_both(
	Player        *player,
	Player        *partner,
	LfTradeAction  action,
	gint64         number,
	GVariant      *item
){
	BothWait wait;

	wait.a = player;
	wait.a_changes = player->trade_changes;
	wait.b = partner;
	wait.b_changes = partner->trade_changes;
	g_assert_true(lf_online_market_trade(player->market, action, NULL, number, item));
	g_assert_true(run_until(player->realm, both_changed, &wait, 10.0));
}

static gboolean
trade_state_is(gpointer data)
{
	TradeWait *wait;

	wait = (TradeWait *)data;
	return lf_online_market_get_trade_state(wait->player->market) == wait->state;
}

static void
wait_trade_state(
	Player       *player,
	LfTradeState  state
){
	TradeWait wait;

	wait.player = player;
	wait.state = state;
	g_assert_true(run_until(player->realm, trade_state_is, &wait, 10.0));
}

/* the trade as @player sees it */
static void
trade_view(
	Player   *player,
	gint64   *my_gold,
	guint    *my_items,
	gint64   *their_gold,
	guint    *their_items,
	gboolean *mine_confirmed,
	gboolean *theirs_confirmed,
	gchar   **message
){
	GVariant *state;
	GVariant *mine;
	GVariant *theirs;

	state = lf_online_market_get_trade(player->market);
	g_assert_nonnull(state);
	g_variant_get(state, "(tussx@a(sa{sv})x@a(sa{sv})bbs)", NULL, NULL, NULL, NULL, my_gold, &mine,
	              their_gold, &theirs, mine_confirmed, theirs_confirmed, message);
	if (my_items != NULL)
		*my_items = (guint)g_variant_n_children(mine);
	if (their_items != NULL)
		*their_items = (guint)g_variant_n_children(theirs);
	g_variant_unref(mine);
	g_variant_unref(theirs);
}

/* ------------------------------------------------------------------ */
/* The purse                                                          */

static void
test_purse(void)
{
	static const gchar *const settings[] = { "market-max-deposit-gold", "5000", NULL };
	Realm realm;
	Player *wren;
	Player *guest;
	g_autoptr(GVariant) body = NULL;
	gint64 withdrawn;

	if (!realm_setup(&realm, settings))
		return;
	wren = player_new(&realm, "wren", "Wren", 10.0);
	g_assert_cmpint(purse(wren), ==, 0);
	deposit(wren, 1200);
	g_assert_cmpint(purse(wren), ==, 1200);
	g_assert_cmpint(lf_online_market_get_purse(wren->market), ==, 1200);
	/* more than one deposit may bring */
	g_assert_cmpint(answer(wren, lf_online_market_coins_request(wren->market, LF_MARKET_ACTION_DEPOSIT,
	                       6000, NULL), NULL), ==, LF_MARKET_STATUS_PRICE);
	/* withdrawals: never more than the purse holds */
	g_assert_cmpint(answer(wren, lf_online_market_coins_request(wren->market, LF_MARKET_ACTION_WITHDRAW,
	                       5000, NULL), NULL), ==, LF_MARKET_STATUS_INSUFFICIENT);
	g_assert_cmpint(answer(wren, lf_online_market_coins_request(wren->market, LF_MARKET_ACTION_WITHDRAW,
	                       200, NULL), &body), ==, LF_MARKET_STATUS_OK);
	g_assert_true(g_variant_lookup(body, "withdrawn", "x", &withdrawn));
	g_assert_cmpint(withdrawn, ==, 200);
	g_assert_cmpint(purse(wren), ==, 1000);
	g_assert_cmpint(answer(wren, lf_online_market_coins_request(wren->market, LF_MARKET_ACTION_WITHDRAW,
	                       0, NULL), NULL), ==, LF_MARKET_STATUS_INVALID);
	/* guests have no purse */
	guest = player_join(&realm, LF_ONLINE_MODE_GUEST, "", "Passing Guest", 12.0);
	g_assert_cmpint(ask(guest, LF_MARKET_ACTION_PURSE, NULL, NULL), ==, LF_MARKET_STATUS_CLOSED);
	realm_teardown(&realm);
}

/* ------------------------------------------------------------------ */
/* Direct trade                                                       */

static void
test_trade_swap(void)
{
	Realm realm;
	Player *wren;
	Player *brisienna;
	g_autoptr(GVariant) sword = NULL;
	g_autoptr(GVariant) shield = NULL;
	g_autoptr(GVariant) entries = NULL;
	g_autoptr(GVariant) body = NULL;
	g_autoptr(GVariant) entry = NULL;
	g_autoptr(GVariant) item = NULL;
	g_autoptr(GVariant) state = NULL;
	g_autofree gchar *name = NULL;
	g_autofree gchar *message = NULL;
	gint64 my_gold;
	gint64 their_gold;
	guint my_items;
	guint their_items;
	gboolean mine_ok;
	gboolean theirs_ok;
	guint64 id;
	guint64 uid;

	if (!realm_setup(&realm, NULL))
		return;
	wren = player_new(&realm, "wren", "Wren", 10.0);
	brisienna = player_new(&realm, "brisienna", "Brisienna", 11.0);
	wait_room(&realm);
	deposit(wren, 100);

	trade(wren, LF_TRADE_ACTION_INVITE, "brisienna", 0, NULL, LF_TRADE_STATE_INVITING);
	wait_trade_state(brisienna, LF_TRADE_STATE_INVITED);
	trade(brisienna, LF_TRADE_ACTION_ACCEPT, "wren", 0, NULL, LF_TRADE_STATE_OPEN);
	wait_trade_state(wren, LF_TRADE_STATE_OPEN);

	sword = item_state(501, LF_ITEM_GROUP_WEAPONS, 5, 120, "rare");
	shield = item_state(502, LF_ITEM_GROUP_ARMOR, 7, 80, NULL);
	trade_both(wren, brisienna, LF_TRADE_ACTION_OFFER_ITEM, 0, sword);
	trade_both(wren, brisienna, LF_TRADE_ACTION_SET_GOLD, 60, NULL);
	trade_both(brisienna, wren, LF_TRADE_ACTION_OFFER_ITEM, 0, shield);
	/* gold not in the purse cannot be offered */
	trade(brisienna, LF_TRADE_ACTION_SET_GOLD, NULL, 10, NULL, LF_TRADE_STATE_OPEN);
	trade_view(brisienna, &my_gold, &my_items, &their_gold, &their_items, &mine_ok, &theirs_ok, &message);
	g_assert_cmpint(my_gold, ==, 0);
	g_assert_cmpstr(message, !=, "");
	g_clear_pointer(&message, g_free);
	g_assert_cmpuint(my_items, ==, 1);
	g_assert_cmpint(their_gold, ==, 60);
	g_assert_cmpuint(their_items, ==, 1);
	/* the offered items are held in escrow, not collectable */
	entries = mailbox(wren);
	g_assert_true(find_entry(entries, LF_MARKET_DELIVERY_ESCROW, &id, NULL));
	g_assert_cmpint(answer(wren, lf_online_market_collect(wren->market, id, NULL), NULL), ==,
	                LF_MARKET_STATUS_DENIED);
	g_clear_pointer(&entries, g_variant_unref);

	/* a confirmation is withdrawn by any change */
	trade_both(wren, brisienna, LF_TRADE_ACTION_CONFIRM, 0, NULL);
	trade_view(brisienna, NULL, NULL, NULL, NULL, &mine_ok, &theirs_ok, NULL);
	g_assert_false(mine_ok);
	g_assert_true(theirs_ok);
	trade_both(wren, brisienna, LF_TRADE_ACTION_SET_GOLD, 50, NULL);
	trade_view(wren, &my_gold, NULL, NULL, NULL, &mine_ok, &theirs_ok, NULL);
	g_assert_cmpint(my_gold, ==, 50);
	g_assert_false(mine_ok);

	/* both confirm: one swap */
	trade(wren, LF_TRADE_ACTION_CONFIRM, NULL, 0, NULL, LF_TRADE_STATE_OPEN);
	trade(brisienna, LF_TRADE_ACTION_CONFIRM, NULL, 0, NULL, LF_TRADE_STATE_DONE);
	wait_trade_state(wren, LF_TRADE_STATE_DONE);
	g_assert_cmpuint(lf_server_market_get_trade_count(lf_server_get_market(realm.server)), ==, 0);
	g_assert_cmpint(purse(wren), ==, 50);
	g_assert_cmpint(purse(brisienna), ==, 50);

	/* each collects what the other gave */
	entries = mailbox(brisienna);
	g_assert_true(find_entry(entries, LF_MARKET_DELIVERY_TRADE, &id, &name));
	g_assert_cmpint(answer(brisienna, lf_online_market_collect(brisienna->market, id, NULL), &body), ==,
	                LF_MARKET_STATUS_OK);
	entry = g_variant_lookup_value(body, "entry", G_VARIANT_TYPE_VARDICT);
	item = g_variant_lookup_value(entry, "item", G_VARIANT_TYPE_VARDICT);
	state = g_variant_lookup_value(item, "state", G_VARIANT_TYPE_VARDICT);
	g_assert_true(g_variant_lookup(state, "uid", "t", &uid));
	g_assert_cmpuint(uid, ==, 501);
	/* collected once only */
	g_assert_cmpint(answer(brisienna, lf_online_market_collect(brisienna->market, id, NULL), NULL), ==,
	                LF_MARKET_STATUS_NOT_FOUND);
	g_clear_pointer(&entries, g_variant_unref);
	entries = mailbox(wren);
	g_assert_true(find_entry(entries, LF_MARKET_DELIVERY_TRADE, &id, NULL));
	g_assert_false(find_entry(entries, LF_MARKET_DELIVERY_ESCROW, &id, NULL));
	realm_teardown(&realm);
}

static void
test_trade_cancel(void)
{
	Realm realm;
	Player *wren;
	Player *brisienna;
	Player *far;
	Player *third;
	g_autoptr(GVariant) sword = NULL;
	g_autoptr(GVariant) entries = NULL;
	g_autofree gchar *message = NULL;
	guint64 id;

	if (!realm_setup(&realm, NULL))
		return;
	wren = player_new(&realm, "wren", "Wren", 10.0);
	brisienna = player_new(&realm, "brisienna", "Brisienna", 11.0);
	far = player_new(&realm, "faraway", "Faraway", 300.0);
	third = player_new(&realm, "third", "Third", 12.0);
	wait_room(&realm);

	/* refused invitations: self, too far, unknown */
	trade(wren, LF_TRADE_ACTION_INVITE, "wren", 0, NULL, LF_TRADE_STATE_CANCELLED);
	trade(wren, LF_TRADE_ACTION_INVITE, "faraway", 0, NULL, LF_TRADE_STATE_CANCELLED);
	trade_view(wren, NULL, NULL, NULL, NULL, NULL, NULL, &message);
	g_assert_nonnull(strstr(message, "Stand next"));
	g_clear_pointer(&message, g_free);
	trade(wren, LF_TRADE_ACTION_INVITE, "nobody", 0, NULL, LF_TRADE_STATE_CANCELLED);
	(void)far;

	trade(wren, LF_TRADE_ACTION_INVITE, "brisienna", 0, NULL, LF_TRADE_STATE_INVITING);
	/* someone already trading cannot be invited */
	trade(third, LF_TRADE_ACTION_INVITE, "brisienna", 0, NULL, LF_TRADE_STATE_CANCELLED);
	/* nothing to change before the invitation is accepted */
	trade(wren, LF_TRADE_ACTION_CONFIRM, NULL, 0, NULL, LF_TRADE_STATE_CANCELLED);
	trade(brisienna, LF_TRADE_ACTION_ACCEPT, "wren", 0, NULL, LF_TRADE_STATE_OPEN);
	sword = item_state(601, LF_ITEM_GROUP_WEAPONS, 2, 50, NULL);
	trade(wren, LF_TRADE_ACTION_OFFER_ITEM, NULL, 0, sword, LF_TRADE_STATE_OPEN);
	/* the empty side cannot be confirmed alone into a swap: brisienna cancels */
	trade(brisienna, LF_TRADE_ACTION_CANCEL, NULL, 0, NULL, LF_TRADE_STATE_CANCELLED);
	wait_trade_state(wren, LF_TRADE_STATE_CANCELLED);
	trade_view(wren, NULL, NULL, NULL, NULL, NULL, NULL, &message);
	g_assert_nonnull(strstr(message, "Brisienna cancelled"));
	g_assert_cmpuint(lf_server_market_get_trade_count(lf_server_get_market(realm.server)), ==, 0);

	/* the offered item came back, collectable */
	entries = mailbox(wren);
	g_assert_false(find_entry(entries, LF_MARKET_DELIVERY_ESCROW, &id, NULL));
	g_assert_true(find_entry(entries, LF_MARKET_DELIVERY_RETURNED, &id, NULL));
	g_assert_cmpint(answer(wren, lf_online_market_collect(wren->market, id, NULL), NULL), ==,
	                LF_MARKET_STATUS_OK);
	g_clear_pointer(&entries, g_variant_unref);
	entries = mailbox(brisienna);
	g_assert_cmpuint(g_variant_n_children(entries), ==, 0);

	/* an item taken back out of an open trade returns at once */
	g_clear_pointer(&entries, g_variant_unref);
	trade(wren, LF_TRADE_ACTION_INVITE, "brisienna", 0, NULL, LF_TRADE_STATE_INVITING);
	trade(brisienna, LF_TRADE_ACTION_ACCEPT, "wren", 0, NULL, LF_TRADE_STATE_OPEN);
	g_clear_pointer(&sword, g_variant_unref);
	sword = item_state(602, LF_ITEM_GROUP_WEAPONS, 2, 50, NULL);
	trade(wren, LF_TRADE_ACTION_OFFER_ITEM, NULL, 0, sword, LF_TRADE_STATE_OPEN);
	trade(wren, LF_TRADE_ACTION_REMOVE_ITEM, NULL, 0, NULL, LF_TRADE_STATE_OPEN);
	entries = mailbox(wren);
	g_assert_true(find_entry(entries, LF_MARKET_DELIVERY_RETURNED, &id, NULL));
	g_assert_false(find_entry(entries, LF_MARKET_DELIVERY_ESCROW, &id, NULL));
	trade(wren, LF_TRADE_ACTION_DECLINE, NULL, 0, NULL, LF_TRADE_STATE_CANCELLED);
	realm_teardown(&realm);
}

typedef struct {
	Player *player;
	guint   count;
} NoticeWait;

static gboolean
noticed(gpointer data)
{
	NoticeWait *wait;

	wait = (NoticeWait *)data;
	return wait->player->notices->len >= wait->count;
}

static void
test_trade_disconnect(void)
{
	Realm realm;
	Player *wren;
	Player *brisienna;
	g_autoptr(GVariant) sword = NULL;
	g_autoptr(GVariant) entries = NULL;
	g_autofree gchar *message = NULL;
	NoticeWait wait;
	guint64 id;

	if (!realm_setup(&realm, NULL))
		return;
	wren = player_new(&realm, "wren", "Wren", 10.0);
	brisienna = player_new(&realm, "brisienna", "Brisienna", 11.0);
	wait_room(&realm);
	trade(wren, LF_TRADE_ACTION_INVITE, "brisienna", 0, NULL, LF_TRADE_STATE_INVITING);
	trade(brisienna, LF_TRADE_ACTION_ACCEPT, "wren", 0, NULL, LF_TRADE_STATE_OPEN);
	sword = item_state(701, LF_ITEM_GROUP_WEAPONS, 3, 90, "epic");
	trade(wren, LF_TRADE_ACTION_OFFER_ITEM, NULL, 0, sword, LF_TRADE_STATE_OPEN);
	wait_trade_state(brisienna, LF_TRADE_STATE_OPEN);

	/* wren drops: the trade is off for brisienna, the escrow returns */
	lf_online_client_disconnect(wren->client);
	g_ptr_array_remove(realm.players, wren);
	wait_trade_state(brisienna, LF_TRADE_STATE_CANCELLED);
	trade_view(brisienna, NULL, NULL, NULL, NULL, NULL, NULL, &message);
	g_assert_nonnull(strstr(message, "Wren left"));
	g_assert_cmpuint(lf_server_market_get_trade_count(lf_server_get_market(realm.server)), ==, 0);

	/* back again: told at the log-in, the item waits */
	wren = player_join(&realm, LF_ONLINE_MODE_LOGIN, "wren", "Wren", 10.0);
	wait.player = wren;
	wait.count = 1;
	g_assert_true(run_until(&realm, noticed, &wait, 10.0));
	entries = mailbox(wren);
	g_assert_true(find_entry(entries, LF_MARKET_DELIVERY_RETURNED, &id, NULL));
	g_assert_cmpint(answer(wren, lf_online_market_collect(wren->market, id, NULL), NULL), ==,
	                LF_MARKET_STATUS_OK);
	realm_teardown(&realm);
}

/* ------------------------------------------------------------------ */
/* Auctions                                                           */

static void
test_auction_flow(void)
{
	Realm realm;
	Player *wren;
	Player *brisienna;
	Player *cyndassa;
	LfServerMarket *market;
	g_autoptr(GVariant) sword = NULL;
	g_autoptr(GVariant) entries = NULL;
	g_autoptr(GVariant) body = NULL;
	g_autoptr(GVariant) sales = NULL;
	g_autofree gchar *lot = NULL;
	GVariantDict args;
	NoticeWait wait;
	gint64 average;
	guint32 count;
	guint64 id;

	if (!realm_setup(&realm, NULL))
		return;
	market = lf_server_get_market(realm.server);
	wren = player_new(&realm, "wren", "Wren", 10.0);
	brisienna = player_new(&realm, "brisienna", "Brisienna", 11.0);
	cyndassa = player_new(&realm, "cyndassa", "Cyndassa", 12.0);
	deposit(wren, 10);
	deposit(brisienna, 1000);
	deposit(cyndassa, 1000);

	/* the deposit: 2 % of the minimum, at least 1, for 12 hours */
	sword = item_state(801, LF_ITEM_GROUP_WEAPONS, 5, 120, "rare");
	g_assert_cmpint(sell(wren, "region-17", sword, "Steel Longsword", "right-hand", 100, 400, &lot), ==,
	                LF_MARKET_STATUS_OK);
	g_assert_cmpint(purse(wren), ==, 8);
	g_assert_cmpuint(lf_server_market_get_listing_count(market, "region-17"), ==, 1);

	/* bids: reserved from the purse, the outbid bidder refunded and told */
	g_assert_cmpint(bid(brisienna, "region-17", lot, 150), ==, LF_MARKET_STATUS_OK);
	g_assert_cmpint(purse(brisienna), ==, 850);
	g_assert_cmpint(bid(cyndassa, "region-17", lot, 150), ==, LF_MARKET_STATUS_PRICE);
	g_assert_cmpint(bid(cyndassa, "region-17", lot, 200), ==, LF_MARKET_STATUS_OK);
	wait.player = brisienna;
	wait.count = 1;
	g_assert_true(run_until(&realm, noticed, &wait, 10.0));
	g_assert_cmpint(purse(brisienna), ==, 1000);
	g_assert_cmpint(purse(cyndassa), ==, 800);

	/* the buyout: the price less the 5 % cut, and the deposit back */
	g_assert_cmpint(answer(brisienna, lf_online_market_lot_request(brisienna->market,
	                       LF_MARKET_ACTION_BUYOUT, "region-17", lot), NULL), ==, LF_MARKET_STATUS_OK);
	g_assert_cmpint(purse(brisienna), ==, 600);
	g_assert_cmpint(purse(cyndassa), ==, 1000);
	g_assert_cmpint(purse(wren), ==, 8 + 400 - 20 + 2);
	g_assert_cmpint(lf_server_market_get_house_balance(market, "region-17"), ==, 20);
	g_assert_cmpuint(lf_server_market_get_listing_count(market, "region-17"), ==, 0);
	/* the lot is gone */
	g_assert_cmpint(bid(cyndassa, "region-17", lot, 500), ==, LF_MARKET_STATUS_NOT_FOUND);

	entries = mailbox(brisienna);
	g_assert_true(find_entry(entries, LF_MARKET_DELIVERY_WON, &id, NULL));
	g_assert_true(find_entry(entries, LF_MARKET_DELIVERY_OUTBID, &id, NULL));
	g_clear_pointer(&entries, g_variant_unref);
	entries = mailbox(wren);
	g_assert_true(find_entry(entries, LF_MARKET_DELIVERY_SOLD, &id, NULL));
	/* a notice is collected (cleared) like any delivery */
	g_assert_cmpint(answer(wren, lf_online_market_collect(wren->market, id, NULL), NULL), ==,
	                LF_MARKET_STATUS_OK);

	/* the price history of the kind */
	g_variant_dict_init(&args, NULL);
	g_variant_dict_insert(&args, "house", "s", "region-17");
	g_variant_dict_insert(&args, "kind", "s", "3:5");
	g_assert_cmpint(ask(wren, LF_MARKET_ACTION_HISTORY, g_variant_dict_end(&args), &body), ==,
	                LF_MARKET_STATUS_OK);
	g_assert_true(g_variant_lookup(body, "count", "u", &count));
	g_assert_cmpuint(count, ==, 1);
	g_assert_true(g_variant_lookup(body, "average", "x", &average));
	g_assert_cmpint(average, ==, 400);
	sales = g_variant_lookup_value(body, "sales", G_VARIANT_TYPE("a(xx)"));
	g_assert_cmpuint(g_variant_n_children(sales), ==, 1);
	/* the gaps unit: and who bought it */
	{
		g_autoptr(GVariant) buyers = NULL;
		const gchar *buyer;

		buyers = g_variant_lookup_value(body, "buyers", G_VARIANT_TYPE_STRING_ARRAY);
		g_assert_nonnull(buyers);
		g_assert_cmpuint(g_variant_n_children(buyers), ==, 1);
		g_variant_get_child(buyers, 0, "&s", &buyer);
		g_assert_cmpstr(buyer, ==, "Brisienna");
	}
	realm_teardown(&realm);
}

static void
test_auction_expiry(void)
{
	Realm realm;
	Player *wren;
	Player *brisienna;
	LfServerMarket *market;
	g_autoptr(GVariant) unsold = NULL;
	g_autoptr(GVariant) wanted = NULL;
	g_autoptr(GVariant) withdrawn = NULL;
	g_autoptr(GVariant) entries = NULL;
	g_autofree gchar *lot_unsold = NULL;
	g_autofree gchar *lot_sold = NULL;
	g_autofree gchar *lot_cancel = NULL;
	guint64 id;

	if (!realm_setup(&realm, NULL))
		return;
	market = lf_server_get_market(realm.server);
	wren = player_new(&realm, "wren", "Wren", 10.0);
	brisienna = player_new(&realm, "brisienna", "Brisienna", 11.0);
	deposit(wren, 100);
	deposit(brisienna, 1000);

	unsold = item_state(901, LF_ITEM_GROUP_ARMOR, 1, 100, NULL);
	wanted = item_state(902, LF_ITEM_GROUP_ARMOR, 2, 500, "uncommon");
	withdrawn = item_state(903, LF_ITEM_GROUP_ARMOR, 3, 50, NULL);
	/* deposits: ceil(500 * 2 %) = 10, the minimum 1, ceil(1000 * 2 %) = 20 */
	g_assert_cmpint(sell(wren, "realm", unsold, "Iron Helm", "head", 500, 0, &lot_unsold), ==,
	                LF_MARKET_STATUS_OK);
	g_assert_cmpint(sell(wren, "realm", wanted, "Steel Boots", "feet", 300, 0, &lot_sold), ==,
	                LF_MARKET_STATUS_OK);
	g_assert_cmpint(sell(wren, "realm", withdrawn, "Leather Cap", "head", 10, 0, &lot_cancel), ==,
	                LF_MARKET_STATUS_OK);
	g_assert_cmpint(purse(wren), ==, 100 - 10 - 6 - 1);
	g_assert_cmpint(bid(brisienna, "realm", lot_sold, 350), ==, LF_MARKET_STATUS_OK);

	/* cancel: only without a bid, only one's own; the deposit is forfeited */
	g_assert_cmpint(answer(brisienna, lf_online_market_lot_request(brisienna->market,
	                       LF_MARKET_ACTION_CANCEL, "realm", lot_cancel), NULL), ==, LF_MARKET_STATUS_DENIED);
	g_assert_cmpint(answer(wren, lf_online_market_lot_request(wren->market,
	                       LF_MARKET_ACTION_CANCEL, "realm", lot_sold), NULL), ==, LF_MARKET_STATUS_DENIED);
	g_assert_cmpint(answer(wren, lf_online_market_lot_request(wren->market,
	                       LF_MARKET_ACTION_CANCEL, "realm", lot_cancel), NULL), ==, LF_MARKET_STATUS_OK);
	g_assert_cmpint(lf_server_market_get_house_balance(market, "realm"), ==, 1);

	/* nothing expires early */
	realm.now += 12 * 3600 - 1;
	g_assert_cmpuint(lf_server_market_sweep(market), ==, 0);
	g_assert_cmpuint(lf_server_market_get_listing_count(market, "realm"), ==, 2);
	/* then both settle: the realm house's cut is 7.5 % */
	realm.now += 2;
	g_assert_cmpuint(lf_server_market_sweep(market), ==, 2);
	g_assert_cmpuint(lf_server_market_get_listing_count(market, "realm"), ==, 0);
	g_assert_cmpint(purse(wren), ==, 83 + 350 - 26 + 6);
	g_assert_cmpint(purse(brisienna), ==, 650);
	g_assert_cmpint(lf_server_market_get_house_balance(market, "realm"), ==, 1 + 10 + 26);
	/* a bid on an expired lot is refused */
	g_assert_cmpint(bid(brisienna, "realm", lot_unsold, 600), ==, LF_MARKET_STATUS_NOT_FOUND);

	entries = mailbox(wren);
	g_assert_true(find_entry(entries, LF_MARKET_DELIVERY_RETURNED, &id, NULL));
	g_assert_true(find_entry(entries, LF_MARKET_DELIVERY_SOLD, &id, NULL));
	g_clear_pointer(&entries, g_variant_unref);
	entries = mailbox(brisienna);
	g_assert_true(find_entry(entries, LF_MARKET_DELIVERY_WON, &id, NULL));
	realm_teardown(&realm);
}

static void
test_houses(void)
{
	Realm realm;
	Player *wren;
	Player *brisienna;
	LfServerMarket *market;
	g_autoptr(GVariant) a = NULL;
	g_autoptr(GVariant) b = NULL;
	g_autoptr(GVariant) body = NULL;
	g_autofree gchar *lot_region = NULL;
	g_autofree gchar *lot_realm = NULL;
	guint32 total;

	if (!realm_setup(&realm, NULL))
		return;
	market = lf_server_get_market(realm.server);
	wren = player_new(&realm, "wren", "Wren", 10.0);
	brisienna = player_new(&realm, "brisienna", "Brisienna", 11.0);
	deposit(wren, 100);
	deposit(brisienna, 5000);
	a = item_state(1001, LF_ITEM_GROUP_WEAPONS, 1, 1000, NULL);
	b = item_state(1002, LF_ITEM_GROUP_WEAPONS, 2, 1000, NULL);
	g_assert_cmpint(sell(wren, "region-3", a, "Dagger", "right-hand", 1000, 1000, &lot_region), ==,
	                LF_MARKET_STATUS_OK);
	g_assert_cmpint(sell(wren, "realm", b, "Shortsword", "right-hand", 1000, 1000, &lot_realm), ==,
	                LF_MARKET_STATUS_OK);

	/* each house shows its own lots only */
	g_assert_cmpint(answer(brisienna, lf_online_market_browse(brisienna->market, "region-3", NULL, NULL,
	                       NULL, LF_MARKET_SORT_PRICE, FALSE, 0, 20), &body), ==, LF_MARKET_STATUS_OK);
	g_assert_true(g_variant_lookup(body, "total", "u", &total));
	g_assert_cmpuint(total, ==, 1);
	g_clear_pointer(&body, g_variant_unref);
	g_assert_cmpint(answer(brisienna, lf_online_market_browse(brisienna->market, "region-4", NULL, NULL,
	                       NULL, LF_MARKET_SORT_PRICE, FALSE, 0, 20), &body), ==, LF_MARKET_STATUS_OK);
	g_assert_true(g_variant_lookup(body, "total", "u", &total));
	g_assert_cmpuint(total, ==, 0);
	/* a lot is bought in its own house only */
	g_assert_cmpint(answer(brisienna, lf_online_market_lot_request(brisienna->market,
	                       LF_MARKET_ACTION_BUYOUT, "realm", lot_region), NULL), ==, LF_MARKET_STATUS_NOT_FOUND);
	/* no such houses */
	g_assert_cmpint(answer(brisienna, lf_online_market_browse(brisienna->market, "region-62", NULL, NULL,
	                       NULL, LF_MARKET_SORT_PRICE, FALSE, 0, 20), NULL), ==, LF_MARKET_STATUS_NOT_FOUND);
	g_assert_cmpint(answer(brisienna, lf_online_market_browse(brisienna->market, "region-03", NULL, NULL,
	                       NULL, LF_MARKET_SORT_PRICE, FALSE, 0, 20), NULL), ==, LF_MARKET_STATUS_NOT_FOUND);

	/* the cuts differ: 5 % regional, 7.5 % realm-wide */
	g_assert_cmpint(answer(brisienna, lf_online_market_lot_request(brisienna->market,
	                       LF_MARKET_ACTION_BUYOUT, "region-3", lot_region), NULL), ==, LF_MARKET_STATUS_OK);
	g_assert_cmpint(answer(brisienna, lf_online_market_lot_request(brisienna->market,
	                       LF_MARKET_ACTION_BUYOUT, "realm", lot_realm), NULL), ==, LF_MARKET_STATUS_OK);
	g_assert_cmpint(lf_server_market_get_house_balance(market, "region-3"), ==, 50);
	g_assert_cmpint(lf_server_market_get_house_balance(market, "realm"), ==, 75);
	g_assert_cmpint(purse(wren), ==, 100 - 40 + 950 + 20 + 925 + 20);
	realm_teardown(&realm);
}

/* the lot names of a browse reply, in order */
static gchar *
browse_names(
	Player      *player,
	const gchar *text,
	const gchar *tier,
	const gchar *slot,
	LfMarketSort sort,
	gboolean     descending,
	guint        page,
	guint        page_size,
	guint32     *total
){
	g_autoptr(GVariant) body = NULL;
	g_autoptr(GVariant) listings = NULL;
	g_autoptr(GString) names = NULL;
	GVariantIter iter;
	GVariant *listing;

	g_assert_cmpint(answer(player, lf_online_market_browse(player->market, "realm", text, tier, slot,
	                       sort, descending, page, page_size), &body), ==, LF_MARKET_STATUS_OK);
	g_assert_true(g_variant_lookup(body, "total", "u", total));
	listings = g_variant_lookup_value(body, "listings", G_VARIANT_TYPE("aa{sv}"));
	names = g_string_new(NULL);
	g_variant_iter_init(&iter, listings);
	while ((listing = g_variant_iter_next_value(&iter)) != NULL) {
		const gchar *name;

		g_assert_true(g_variant_lookup(listing, "name", "&s", &name));
		if (names->len > 0)
			g_string_append_c(names, ',');
		g_string_append(names, name);
		g_variant_unref(listing);
	}
	return g_string_free(g_steal_pointer(&names), FALSE);
}

static void
test_search(void)
{
	static const struct {
		const gchar *name;
		const gchar *slot;
		const gchar *tier;
		gint64       price;
	} goods[] = {
		{ "Iron Ring", "ring0", "common", 50 },
		{ "Silver Ring", "ring1", "rare", 300 },
		{ "Steel Helm", "head", "uncommon", 120 },
		{ "Ebony Helm", "head", "epic", 900 },
		{ "Iron Dagger", "right-hand", "common", 20 },
		{ "Elven Dagger", "right-hand", "rare", 400 },
		{ "Glass Boots", "feet", "epic", 700 }
	};
	Realm realm;
	Player *wren;
	Player *brisienna;
	guint32 total;
	guint i;
	gchar *names;

	if (!realm_setup(&realm, NULL))
		return;
	wren = player_new(&realm, "wren", "Wren", 10.0);
	brisienna = player_new(&realm, "brisienna", "Brisienna", 11.0);
	deposit(wren, 1000);
	for (i = 0; i < G_N_ELEMENTS(goods); i++) {
		g_autoptr(GVariant) state = NULL;

		state = item_state(2000 + i, LF_ITEM_GROUP_JEWELLERY, (gint)i, 1000, goods[i].tier);
		g_assert_cmpint(sell(wren, "realm", state, goods[i].name, goods[i].slot, goods[i].price, 0, NULL),
		                ==, LF_MARKET_STATUS_OK);
	}

#define EXPECT(expected, ...) \
	names = browse_names(__VA_ARGS__, &total); \
	g_assert_cmpstr(names, ==, expected); \
	g_free(names)

	/* sorting, both ways; pages are stable */
	EXPECT("Iron Dagger,Iron Ring,Steel Helm", brisienna, NULL, NULL, NULL, LF_MARKET_SORT_PRICE, FALSE, 0, 3);
	g_assert_cmpuint(total, ==, 7);
	EXPECT("Silver Ring,Elven Dagger,Glass Boots", brisienna, NULL, NULL, NULL, LF_MARKET_SORT_PRICE, FALSE, 1, 3);
	EXPECT("Ebony Helm", brisienna, NULL, NULL, NULL, LF_MARKET_SORT_PRICE, FALSE, 2, 3);
	EXPECT("", brisienna, NULL, NULL, NULL, LF_MARKET_SORT_PRICE, FALSE, 3, 3);
	EXPECT("Ebony Helm,Glass Boots", brisienna, NULL, NULL, NULL, LF_MARKET_SORT_PRICE, TRUE, 0, 2);
	EXPECT("Ebony Helm,Elven Dagger,Glass Boots", brisienna, NULL, NULL, NULL, LF_MARKET_SORT_NAME, FALSE, 0, 3);
	EXPECT("Iron Ring,Iron Dagger", brisienna, NULL, NULL, NULL, LF_MARKET_SORT_TIER, FALSE, 0, 2);

	/* filters: tier, slot class, words of the name */
	EXPECT("Silver Ring,Elven Dagger", brisienna, NULL, "rare", NULL, LF_MARKET_SORT_PRICE, FALSE, 0, 10);
	g_assert_cmpuint(total, ==, 2);
	EXPECT("Iron Ring,Silver Ring", brisienna, NULL, NULL, "ring", LF_MARKET_SORT_PRICE, FALSE, 0, 10);
	EXPECT("Steel Helm,Ebony Helm", brisienna, "helm", NULL, NULL, LF_MARKET_SORT_PRICE, FALSE, 0, 10);
	EXPECT("Iron Dagger", brisienna, "iron dag", NULL, NULL, LF_MARKET_SORT_PRICE, FALSE, 0, 10);
	EXPECT("Ebony Helm", brisienna, "helm", "epic", "head", LF_MARKET_SORT_PRICE, FALSE, 0, 10);
#undef EXPECT

	/* a price range and bad searches */
	{
		g_autoptr(GVariant) body = NULL;
		GVariantDict args;

		g_variant_dict_init(&args, NULL);
		g_variant_dict_insert(&args, "house", "s", "realm");
		g_variant_dict_insert(&args, "min-price", "x", (gint64)100);
		g_variant_dict_insert(&args, "max-price", "x", (gint64)400);
		g_assert_cmpint(ask(brisienna, LF_MARKET_ACTION_BROWSE, g_variant_dict_end(&args), &body), ==,
		                LF_MARKET_STATUS_OK);
		g_assert_true(g_variant_lookup(body, "total", "u", &total));
		g_assert_cmpuint(total, ==, 3);
		g_variant_dict_init(&args, NULL);
		g_variant_dict_insert(&args, "house", "s", "realm");
		g_variant_dict_insert(&args, "page-size", "u", (guint32)500);
		g_assert_cmpint(ask(brisienna, LF_MARKET_ACTION_BROWSE, g_variant_dict_end(&args), NULL), ==,
		                LF_MARKET_STATUS_INVALID);
		g_variant_dict_init(&args, NULL);
		g_variant_dict_insert(&args, "house", "s", "realm");
		g_variant_dict_insert(&args, "tier", "s", "shiny");
		g_assert_cmpint(ask(brisienna, LF_MARKET_ACTION_BROWSE, g_variant_dict_end(&args), NULL), ==,
		                LF_MARKET_STATUS_INVALID);
		g_variant_dict_init(&args, NULL);
		g_variant_dict_insert(&args, "house", "s", "realm");
		g_variant_dict_insert(&args, "page", "s", "wrong type");
		g_assert_cmpint(ask(brisienna, LF_MARKET_ACTION_BROWSE, g_variant_dict_end(&args), NULL), ==,
		                LF_MARKET_STATUS_OK);
	}
	/* the seller's own view */
	{
		g_autoptr(GVariant) body = NULL;
		g_autoptr(GVariant) selling = NULL;

		g_assert_cmpint(ask(wren, LF_MARKET_ACTION_MINE, NULL, &body), ==, LF_MARKET_STATUS_OK);
		selling = g_variant_lookup_value(body, "selling", G_VARIANT_TYPE("aa{sv}"));
		g_assert_cmpuint(g_variant_n_children(selling), ==, G_N_ELEMENTS(goods));
	}
	realm_teardown(&realm);
}

/* ------------------------------------------------------------------ */
/* Abuse                                                              */

static void
test_abuse(void)
{
	static const gchar *const settings[] = {
		"market-max-listings", "2", "market-price-factor", "10", NULL
	};
	Realm realm;
	Player *wren;
	Player *brisienna;
	g_autoptr(GVariant) a = NULL;
	g_autoptr(GVariant) b = NULL;
	g_autoptr(GVariant) c = NULL;
	g_autoptr(GVariant) gold = NULL;
	g_autoptr(GVariant) quest = NULL;
	g_autoptr(GVariant) broken = NULL;
	g_autofree gchar *lot = NULL;

	if (!realm_setup(&realm, settings))
		return;
	wren = player_new(&realm, "wren", "Wren", 10.0);
	brisienna = player_new(&realm, "brisienna", "Brisienna", 11.0);
	deposit(wren, 100);
	deposit(brisienna, 30);

	a = item_state(3001, LF_ITEM_GROUP_WEAPONS, 1, 10, NULL);
	b = item_state(3002, LF_ITEM_GROUP_WEAPONS, 2, 10, NULL);
	c = item_state(3003, LF_ITEM_GROUP_WEAPONS, 3, 10, NULL);
	/* price bounds: positive, buyout above the minimum, at most ten times the value */
	g_assert_cmpint(sell(wren, "realm", a, "A", "right-hand", 0, 0, NULL), ==, LF_MARKET_STATUS_PRICE);
	g_assert_cmpint(sell(wren, "realm", a, "A", "right-hand", 50, 40, NULL), ==, LF_MARKET_STATUS_PRICE);
	g_assert_cmpint(sell(wren, "realm", a, "A", "right-hand", 200, 0, NULL), ==, LF_MARKET_STATUS_PRICE);
	g_assert_cmpint(sell(wren, "realm", a, "A", "right-hand", 50, 101, NULL), ==, LF_MARKET_STATUS_PRICE);
	/* the listing limit */
	g_assert_cmpint(sell(wren, "realm", a, "A", "right-hand", 50, 100, &lot), ==, LF_MARKET_STATUS_OK);
	g_assert_cmpint(sell(wren, "region-1", b, "B", "right-hand", 50, 0, NULL), ==, LF_MARKET_STATUS_OK);
	g_assert_cmpint(sell(wren, "realm", c, "C", "right-hand", 50, 0, NULL), ==, LF_MARKET_STATUS_LIMIT);

	/* no self-bids; a short purse; bids must beat the price */
	g_assert_cmpint(bid(wren, "realm", lot, 60), ==, LF_MARKET_STATUS_DENIED);
	g_assert_cmpint(bid(brisienna, "realm", lot, 40), ==, LF_MARKET_STATUS_PRICE);
	g_assert_cmpint(bid(brisienna, "realm", lot, 60), ==, LF_MARKET_STATUS_INSUFFICIENT);
	g_assert_cmpint(answer(brisienna, lf_online_market_lot_request(brisienna->market,
	                       LF_MARKET_ACTION_BUYOUT, "realm", lot), NULL), ==, LF_MARKET_STATUS_INSUFFICIENT);
	g_assert_cmpint(purse(brisienna), ==, 30);
	g_assert_cmpint(bid(brisienna, "realm", "l999", 60), ==, LF_MARKET_STATUS_NOT_FOUND);

	/* goods the market never takes */
	gold = item_state(3004, LF_ITEM_GROUP_CURRENCY, 0, 1, NULL);
	g_assert_cmpint(sell(brisienna, "realm", gold, "Gold", "none", 5, 0, NULL), ==, LF_MARKET_STATUS_ITEM);
	{
		GVariantDict dict;
		GVariantDict magic;

		g_variant_dict_init(&dict, a);
		g_variant_dict_init(&magic, NULL);
		g_variant_dict_insert(&magic, "quest-uid", "t", (guint64)77);
		g_variant_dict_insert_value(&dict, "magic", g_variant_dict_end(&magic));
		g_variant_dict_insert(&dict, "uid", "t", (guint64)3005);
		quest = g_variant_ref_sink(g_variant_dict_end(&dict));
		g_variant_dict_init(&dict, a);
		g_variant_dict_remove(&dict, "weight");
		broken = g_variant_ref_sink(g_variant_dict_end(&dict));
	}
	g_assert_cmpint(sell(brisienna, "realm", quest, "Q", "none", 5, 0, NULL), ==, LF_MARKET_STATUS_ITEM);
	g_assert_cmpint(sell(brisienna, "realm", broken, "X", "none", 5, 0, NULL), ==, LF_MARKET_STATUS_ITEM);
	g_assert_cmpint(sell(brisienna, "realm", c, "C\x01", "none", 5, 0, NULL), ==, LF_MARKET_STATUS_ITEM);
	g_assert_cmpint(sell(brisienna, "realm", c, "C", "elbow", 5, 0, NULL), ==, LF_MARKET_STATUS_ITEM);
	/* malformed requests */
	g_assert_cmpint(ask(brisienna, LF_MARKET_ACTION_SELL, NULL, NULL), ==, LF_MARKET_STATUS_NOT_FOUND);
	g_assert_cmpint(answer(brisienna, lf_online_market_collect(brisienna->market, 12345, NULL), NULL), ==,
	                LF_MARKET_STATUS_NOT_FOUND);
	realm_teardown(&realm);
}

static void
test_rate_limit(void)
{
	Realm realm;
	Player *wren;
	guint limited;
	guint i;

	if (!realm_configure(&realm, NULL))
		return;
	g_object_set(realm.config, "market-burst", 5u, "market-rate", 0.01, NULL);
	start_server(&realm);
	wren = player_new(&realm, "wren", "Wren", 10.0);
	limited = 0;
	for (i = 0; i < 8; i++) {
		if (ask(wren, LF_MARKET_ACTION_PURSE, NULL, NULL) == LF_MARKET_STATUS_RATE_LIMITED)
			limited++;
	}
	g_assert_cmpuint(limited, ==, 3);
	realm_teardown(&realm);
}

/* ------------------------------------------------------------------ */
/* Start-up reconciliation                                            */

static void
test_reconcile(void)
{
	static const gchar *const escrow_accounts[] = { "wren", NULL };
	Realm realm;
	Player *wren;
	g_autoptr(LfServerStore) store = NULL;
	g_autoptr(LrgMmoMarket) ledger = NULL;
	g_autoptr(LfMarketItem) pending_item = NULL;
	g_autoptr(LfMarketItem) escrow_item = NULL;
	g_autoptr(LfServerMailbox) box = NULL;
	g_autoptr(LfServerDelivery) escrow = NULL;
	g_autoptr(GVariant) realm_section = NULL;
	g_autoptr(GVariant) state_a = NULL;
	g_autoptr(GVariant) state_b = NULL;
	g_autoptr(GVariant) entries = NULL;
	g_autoptr(GError) error = NULL;
	GVariantBuilder listings;
	GVariantDict listing;
	GVariantDict section;
	GVariantDict sections;
	GVariantDict market;
	guint64 id;

	if (!realm_configure(&realm, NULL))
		return;
	/* what a crash leaves: a listing written but never opened (its item
	 * minted to the seller), and trade escrow of a trade that died */
	store = lf_server_store_new(realm.store, &error);
	g_assert_no_error(error);
	realm_section = lf_server_store_load_realm(store, "Market Realm", &error);
	g_assert_no_error(error);
	ledger = lrg_mmo_market_new(LRG_MMO_STORE(lf_server_store_get_backend(store)));
	state_a = item_state(4001, LF_ITEM_GROUP_WEAPONS, 1, 10, NULL);
	state_b = item_state(4002, LF_ITEM_GROUP_WEAPONS, 2, 10, NULL);
	pending_item = lf_market_item_new(state_a, "Lost Blade", LF_ITEM_GROUP_WEAPONS, 1, LF_ITEM_TIER_NONE,
	                                  "right-hand", 10);
	lf_market_item_set_id(pending_item, "i90");
	escrow_item = lf_market_item_new(state_b, "Held Blade", LF_ITEM_GROUP_WEAPONS, 2, LF_ITEM_TIER_NONE,
	                                 "right-hand", 10);
	lf_market_item_set_id(escrow_item, "i91");
	{
		g_autoptr(GBytes) metadata = g_bytes_new_static("x", 1);

		g_assert_true(lrg_mmo_market_mint_item(ledger, "i90", "wren", "item-3-1", metadata, &error));
		g_assert_true(lrg_mmo_market_mint_item(ledger, "i91", "wren", "item-3-2", metadata, &error));
	}
	g_variant_dict_init(&listing, NULL);
	g_variant_dict_insert(&listing, "lot", "s", "l90");
	g_variant_dict_insert(&listing, "seller", "s", "wren");
	g_variant_dict_insert(&listing, "seller-name", "s", "Wren");
	g_variant_dict_insert_value(&listing, "item", lf_market_item_to_variant(pending_item));
	g_variant_dict_insert(&listing, "minimum", "x", (gint64)5);
	g_variant_dict_insert(&listing, "buyout", "x", (gint64)0);
	g_variant_dict_insert(&listing, "deposit", "x", (gint64)1);
	g_variant_dict_insert(&listing, "cut", "u", (guint32)50);
	g_variant_dict_insert(&listing, "created", "x", realm.now);
	g_variant_dict_insert(&listing, "expiry", "x", realm.now + 3600);
	g_variant_dict_insert(&listing, "bidder", "s", "");
	g_variant_dict_insert(&listing, "bid", "x", (gint64)0);
	g_variant_dict_insert(&listing, "pending", "b", TRUE);
	g_variant_builder_init(&listings, G_VARIANT_TYPE("aa{sv}"));
	g_variant_builder_add_value(&listings, g_variant_dict_end(&listing));
	g_variant_dict_init(&sections, NULL);
	g_variant_dict_init(&section, NULL);
	g_variant_dict_insert_value(&section, "entries", g_variant_builder_end(&listings));
	g_variant_dict_insert_value(&sections, "listings", g_variant_dict_end(&section));
	g_assert_true(lf_server_store_save_record(store, LF_SERVER_RECORD_HOUSE, "region-5",
	                                            g_variant_dict_end(&sections), &error));
	g_assert_no_error(error);
	box = lf_server_mailbox_new(store);
	escrow = lf_server_delivery_new(LF_MARKET_DELIVERY_ESCROW, escrow_item, 0, NULL, "", "held");
	lf_server_delivery_set_trade(escrow, 7);
	g_assert_cmpuint(lf_server_delivery_queue_deliver(LF_SERVER_DELIVERY_QUEUE(box), "wren", escrow,
	                                                  &error), ==, 1);
	g_variant_dict_init(&market, NULL);
	g_variant_dict_insert(&market, "next-lot", "t", (guint64)100);
	g_variant_dict_insert(&market, "next-item", "t", (guint64)100);
	g_variant_dict_insert(&market, "next-trade", "t", (guint64)100);
	g_variant_dict_insert_value(&market, "escrow", g_variant_new_strv(escrow_accounts, -1));
	g_assert_true(lf_server_store_save_realm_section(store, "market", g_variant_dict_end(&market), &error));
	g_assert_no_error(error);
	g_clear_object(&box);
	g_clear_object(&ledger);
	g_clear_object(&store);

	/* the server starts: both items come back to wren */
	start_server(&realm);
	g_assert_cmpuint(lf_server_market_get_listing_count(lf_server_get_market(realm.server), NULL), ==, 0);
	wren = player_new(&realm, "wren", "Wren", 10.0);
	entries = mailbox(wren);
	g_assert_cmpuint(g_variant_n_children(entries), ==, 2);
	g_assert_false(find_entry(entries, LF_MARKET_DELIVERY_ESCROW, &id, NULL));
	g_assert_true(find_entry(entries, LF_MARKET_DELIVERY_RETURNED, &id, NULL));
	g_assert_cmpint(answer(wren, lf_online_market_collect(wren->market, id, NULL), NULL), ==, LF_MARKET_STATUS_OK);
	realm_teardown(&realm);
}

/* ------------------------------------------------------------------ */
/* Intents, lost answers and restarts                                 */

/* a market request with a fixed request id (as a client after a restart
 * of its own counter would send) */
static void
send_fixed(
	Player         *player,
	guint64         request,
	LfMarketAction  action,
	GVariant       *args
){
	g_assert_true(lf_online_client_send(player->client, LF_ONLINE_OPCODE_MARKET,
	                                    g_variant_new("(tu@a{sv})", request, (guint32)action, args)));
}

static GVariant *
coins_args(
	gint64       coins,
	const gchar *intent
){
	GVariantDict args;

	g_variant_dict_init(&args, NULL);
	g_variant_dict_insert(&args, "coins", "x", coins);
	if (intent != NULL)
		g_variant_dict_insert(&args, "intent", "s", intent);
	return g_variant_dict_end(&args);
}

static LfMarketStatus
coins(
	Player         *player,
	LfMarketAction  action,
	gint64          amount,
	const gchar    *intent
){
	return answer(player, lf_online_market_coins_request(player->market, action, amount, intent), NULL);
}

typedef struct {
	Realm       *realm;
	const gchar *account;
	gint64       coins;
} PurseWait;

static gboolean
server_purse_is(gpointer data)
{
	PurseWait *wait;

	wait = (PurseWait *)data;
	return lf_server_market_get_purse(lf_server_get_market(wait->realm->server), wait->account) ==
	       wait->coins;
}

static gboolean
is_down(gpointer data)
{
	LfOnlineState state;

	state = lf_online_client_get_state(LF_ONLINE_CLIENT(data));
	return state != LF_ONLINE_STATE_ONLINE;
}

/* the server crashes (stops without a word) and starts again on the same
 * store; @player notices and logs in again */
static void
restart_and_return(
	Realm  *realm,
	Player *player
){
	stop_server(realm);
	g_assert_true(run_until(realm, is_down, player->client, 10.0));
	start_server(realm);
	g_assert_true(lf_online_client_connect(player->client, "localhost", lf_server_get_port(realm->server),
	                                       LF_ONLINE_MODE_LOGIN, player->account, PASSWORD, NULL, NULL));
	g_assert_true(run_until(realm, is_settled, player->client, 30.0));
	g_assert_cmpint(lf_online_client_get_state(player->client), ==, LF_ONLINE_STATE_ONLINE);
	g_assert_true(lf_online_client_enter(player->client, ROOM, 10.0, 0.0, 10.0, 0.0));
}

static void
test_intents(void)
{
	Realm realm;
	Player *wren;
	g_autoptr(GVariant) sword = NULL;
	g_autoptr(GVariant) other = NULL;
	g_autoptr(GVariant) body = NULL;
	g_autofree gchar *message = NULL;
	PurseWait wait;
	GVariantDict args;

	if (!realm_setup(&realm, NULL))
		return;
	wren = player_new(&realm, "wren", "Wren", 10.0);
	wait_room(&realm);

	/* asking the nearest player with nobody near is refused */
	trade(wren, LF_TRADE_ACTION_INVITE, "", 0, NULL, LF_TRADE_STATE_CANCELLED);
	trade_view(wren, NULL, NULL, NULL, NULL, NULL, NULL, &message);
	g_assert_cmpstr(message, ==, "Nobody stands near enough to trade");
	g_assert_cmpuint(lf_server_market_get_trade_count(lf_server_get_market(realm.server)), ==, 0);

	/* one intent, one deposit: the repeat is answered, never applied */
	g_assert_cmpint(coins(wren, LF_MARKET_ACTION_DEPOSIT, 100, "dep-a"), ==, LF_MARKET_STATUS_OK);
	g_assert_cmpint(coins(wren, LF_MARKET_ACTION_DEPOSIT, 100, "dep-a"), ==, LF_MARKET_STATUS_OK);
	g_assert_cmpint(purse(wren), ==, 100);
	/* the same intent naming another amount is refused */
	g_assert_cmpint(coins(wren, LF_MARKET_ACTION_DEPOSIT, 50, "dep-a"), !=, LF_MARKET_STATUS_OK);
	g_assert_cmpint(purse(wren), ==, 100);
	g_assert_cmpint(coins(wren, LF_MARKET_ACTION_WITHDRAW, 30, "wd-a"), ==, LF_MARKET_STATUS_OK);
	g_assert_cmpint(coins(wren, LF_MARKET_ACTION_WITHDRAW, 30, "wd-a"), ==, LF_MARKET_STATUS_OK);
	g_assert_cmpint(purse(wren), ==, 70);
	/* a malformed intent */
	g_assert_cmpint(coins(wren, LF_MARKET_ACTION_DEPOSIT, 10, "no/slashes"), ==, LF_MARKET_STATUS_INVALID);

	/* a reused request id without an intent is a new deposit each time
	 * (request ids are no operation ids) */
	send_fixed(wren, 5, LF_MARKET_ACTION_DEPOSIT, coins_args(10, NULL));
	send_fixed(wren, 5, LF_MARKET_ACTION_DEPOSIT, coins_args(10, NULL));
	wait.realm = &realm;
	wait.account = "wren";
	wait.coins = 90;
	g_assert_true(run_until(&realm, server_purse_is, &wait, 10.0));
	send_fixed(wren, 6, LF_MARKET_ACTION_WITHDRAW, coins_args(5, NULL));
	send_fixed(wren, 6, LF_MARKET_ACTION_WITHDRAW, coins_args(5, NULL));
	wait.coins = 80;
	g_assert_true(run_until(&realm, server_purse_is, &wait, 10.0));

	/* one intent lists one item: a repeat (another item, the same intent)
	 * is refused and changes nothing */
	sword = item_state(901, LF_ITEM_GROUP_WEAPONS, 3, 90, NULL);
	other = item_state(902, LF_ITEM_GROUP_WEAPONS, 4, 90, NULL);
	g_assert_cmpint(answer(wren, lf_online_market_sell(wren->market, "region-3", sword, "Saber", "right-hand",
	                       20, 0, LF_MARKET_DURATION_SHORT, "sell-a"), NULL), ==, LF_MARKET_STATUS_OK);
	g_assert_cmpint(answer(wren, lf_online_market_sell(wren->market, "region-3", other, "Axe", "right-hand",
	                       20, 0, LF_MARKET_DURATION_SHORT, "sell-a"), &body), ==, LF_MARKET_STATUS_FAILED);
	g_assert_cmpuint(lf_server_market_get_listing_count(lf_server_get_market(realm.server), NULL), ==, 1);
	g_assert_cmpint(purse(wren), ==, 79);
	/* a malformed sell intent */
	g_variant_dict_init(&args, NULL);
	g_variant_dict_insert(&args, "house", "s", "region-3");
	g_variant_dict_insert_value(&args, "item", other);
	g_variant_dict_insert(&args, "minimum", "x", (gint64)20);
	g_variant_dict_insert(&args, "buyout", "x", (gint64)0);
	g_variant_dict_insert(&args, "duration", "u", (guint32)0);
	g_variant_dict_insert(&args, "intent", "s", "bad intent");
	g_assert_cmpint(ask(wren, LF_MARKET_ACTION_SELL, g_variant_dict_end(&args), NULL), ==,
	                LF_MARKET_STATUS_INVALID);
	realm_teardown(&realm);
}

/* one (action, intent, item) of a RESOLVE */
static void
add_pending(
	GVariantBuilder *builder,
	LfMarketAction   action,
	const gchar     *intent,
	const gchar     *item
){
	g_variant_builder_add(builder, "(uss)", (guint32)action, intent, item);
}

/* the outcome of @intent in a RESOLVE body; its entry in @entry */
static gboolean
resolved_applied(
	GVariant     *body,
	const gchar  *intent,
	GVariant    **entry
){
	g_autoptr(GVariant) list = NULL;
	GVariantIter iter;
	GVariant *outcome;
	gboolean found;
	gboolean applied;

	list = g_variant_lookup_value(body, "resolved", G_VARIANT_TYPE("aa{sv}"));
	g_assert_nonnull(list);
	found = FALSE;
	applied = FALSE;
	g_variant_iter_init(&iter, list);
	while ((outcome = g_variant_iter_next_value(&iter)) != NULL) {
		const gchar *name;

		g_assert_true(g_variant_lookup(outcome, "intent", "&s", &name));
		if (g_strcmp0(name, intent) == 0) {
			found = TRUE;
			g_assert_true(g_variant_lookup(outcome, "applied", "b", &applied));
			if (entry != NULL)
				*entry = g_variant_lookup_value(outcome, "entry", G_VARIANT_TYPE_VARDICT);
		}
		g_variant_unref(outcome);
	}
	g_assert_true(found);
	return applied;
}

static void
test_resolve(void)
{
	Realm realm;
	Player *wren;
	g_autoptr(GVariant) sword = NULL;
	g_autoptr(GVariant) body = NULL;
	g_autoptr(GVariant) entries = NULL;
	g_autoptr(GVariant) entry = NULL;
	g_autoptr(GVariant) item = NULL;
	g_autofree gchar *lot = NULL;
	GVariantBuilder pending;
	GVariantIter iter;
	GVariant *record;
	gchar *item_id;
	guint64 id;
	guint64 uid;

	if (!realm_setup(&realm, NULL))
		return;
	wren = player_new(&realm, "wren", "Wren", 10.0);
	g_assert_cmpint(coins(wren, LF_MARKET_ACTION_DEPOSIT, 100, "dep-0"), ==, LF_MARKET_STATUS_OK);
	/* an item waiting in the mailbox: listed, then withdrawn */
	sword = item_state(911, LF_ITEM_GROUP_WEAPONS, 3, 90, NULL);
	g_assert_cmpint(answer(wren, lf_online_market_sell(wren->market, "region-3", sword, "Saber", "right-hand",
	                       20, 0, LF_MARKET_DURATION_SHORT, "sell-0"), &body), ==, LF_MARKET_STATUS_OK);
	g_assert_true(g_variant_lookup(body, "lot", "s", &lot));
	g_clear_pointer(&body, g_variant_unref);
	g_assert_cmpint(answer(wren, lf_online_market_lot_request(wren->market, LF_MARKET_ACTION_CANCEL,
	                       "region-3", lot), NULL), ==, LF_MARKET_STATUS_OK);
	entries = mailbox(wren);
	item_id = NULL;
	id = 0;
	g_variant_iter_init(&iter, entries);
	while ((record = g_variant_iter_next_value(&iter)) != NULL) {
		const gchar *found;

		if (g_variant_lookup(record, "item-id", "&s", &found) && found[0] != '\0') {
			item_id = g_strdup(found);
			g_assert_true(g_variant_lookup(record, "id", "t", &id));
		}
		g_variant_unref(record);
	}
	g_assert_nonnull(item_id);

	/* the server carries out a deposit, a withdrawal and a collect and
	 * then restarts: what the client may not have heard (the goods'
	 * side of a lost answer is test-online-goods) is still known */
	g_assert_cmpint(coins(wren, LF_MARKET_ACTION_DEPOSIT, 40, "dep-1"), ==, LF_MARKET_STATUS_OK);
	g_assert_cmpint(coins(wren, LF_MARKET_ACTION_WITHDRAW, 25, "wd-1"), ==, LF_MARKET_STATUS_OK);
	g_assert_cmpint(answer(wren, lf_online_market_collect(wren->market, id, "col-1"), NULL), ==,
	                LF_MARKET_STATUS_OK);
	restart_and_return(&realm, wren);

	/* RESOLVE says what happened, per intent */
	g_variant_builder_init(&pending, G_VARIANT_TYPE("a(uss)"));
	add_pending(&pending, LF_MARKET_ACTION_DEPOSIT, "dep-1", "");
	add_pending(&pending, LF_MARKET_ACTION_DEPOSIT, "dep-never", "");
	add_pending(&pending, LF_MARKET_ACTION_WITHDRAW, "wd-1", "");
	add_pending(&pending, LF_MARKET_ACTION_WITHDRAW, "wd-never", "");
	add_pending(&pending, LF_MARKET_ACTION_SELL, "sell-0", "");
	add_pending(&pending, LF_MARKET_ACTION_SELL, "sell-never", "");
	add_pending(&pending, LF_MARKET_ACTION_COLLECT, "col-1", item_id);
	add_pending(&pending, LF_MARKET_ACTION_COLLECT, "col-never", item_id);
	add_pending(&pending, LF_MARKET_ACTION_COLLECT, "col-notice", "");
	g_assert_cmpint(answer(wren, lf_online_market_resolve(wren->market, g_variant_builder_end(&pending)),
	                       &body), ==, LF_MARKET_STATUS_OK);
	g_assert_true(resolved_applied(body, "dep-1", NULL));
	g_assert_false(resolved_applied(body, "dep-never", NULL));
	g_assert_true(resolved_applied(body, "wd-1", NULL));
	g_assert_false(resolved_applied(body, "wd-never", NULL));
	g_assert_true(resolved_applied(body, "sell-0", NULL));
	g_assert_false(resolved_applied(body, "sell-never", NULL));
	g_assert_false(resolved_applied(body, "col-never", NULL));
	g_assert_false(resolved_applied(body, "col-notice", NULL));
	g_assert_true(resolved_applied(body, "col-1", &entry));
	g_assert_nonnull(entry);
	item = g_variant_lookup_value(entry, "item", G_VARIANT_TYPE_VARDICT);
	g_assert_nonnull(item);
	{
		g_autoptr(GVariant) state = g_variant_lookup_value(item, "state", G_VARIANT_TYPE_VARDICT);

		g_assert_nonnull(state);
		g_assert_true(g_variant_lookup(state, "uid", "t", &uid));
		g_assert_cmpuint(uid, ==, 911);
	}
	/* nothing moved by asking: the purse and the mailbox are as they were */
	g_assert_cmpint(purse(wren), ==, 114);
	g_clear_pointer(&entries, g_variant_unref);
	entries = mailbox(wren);
	g_assert_cmpuint(g_variant_n_children(entries), ==, 0);
	/* hostile input: too many, malformed */
	g_variant_builder_init(&pending, G_VARIANT_TYPE("a(uss)"));
	for (id = 0; id < 65; id++)
		add_pending(&pending, LF_MARKET_ACTION_DEPOSIT, "x", "");
	g_clear_pointer(&body, g_variant_unref);
	g_assert_cmpint(answer(wren, lf_online_market_resolve(wren->market, g_variant_builder_end(&pending)),
	                       &body), ==, LF_MARKET_STATUS_INVALID);
	g_assert_cmpint(ask(wren, LF_MARKET_ACTION_RESOLVE, NULL, NULL), ==, LF_MARKET_STATUS_INVALID);
	g_free(item_id);
	realm_teardown(&realm);
}

/* bids from two players on one lot before either is answered: the server
 * takes them in order, the ledger keeps every coin */
static void
test_concurrent_bids(void)
{
	Realm realm;
	Player *wren;
	Player *brisienna;
	Player *lysandus;
	g_autoptr(GVariant) sword = NULL;
	g_autofree gchar *lot = NULL;
	LfServerMarket *market;
	guint64 first;
	guint64 second;
	LfMarketStatus a;
	LfMarketStatus b;
	gint64 total;

	if (!realm_setup(&realm, NULL))
		return;
	wren = player_new(&realm, "wren", "Wren", 10.0);
	brisienna = player_new(&realm, "brisienna", "Brisienna", 11.0);
	lysandus = player_new(&realm, "lysandus", "Lysandus", 12.0);
	market = lf_server_get_market(realm.server);
	deposit(wren, 50);
	deposit(brisienna, 500);
	deposit(lysandus, 500);
	sword = item_state(921, LF_ITEM_GROUP_WEAPONS, 3, 90, NULL);
	g_assert_cmpint(sell(wren, "region-3", sword, "Saber", "right-hand", 100, 300, &lot), ==,
	                LF_MARKET_STATUS_OK);
	/* the same price at once: one leads, the other is refused */
	first = lf_online_market_bid(brisienna->market, "region-3", lot, 150);
	second = lf_online_market_bid(lysandus->market, "region-3", lot, 150);
	a = answer(brisienna, first, NULL);
	b = answer(lysandus, second, NULL);
	g_assert_true((a == LF_MARKET_STATUS_OK) != (b == LF_MARKET_STATUS_OK));
	/* both buy out at once: exactly one gets it */
	first = lf_online_market_lot_request(brisienna->market, LF_MARKET_ACTION_BUYOUT, "region-3", lot);
	second = lf_online_market_lot_request(lysandus->market, LF_MARKET_ACTION_BUYOUT, "region-3", lot);
	a = answer(brisienna, first, NULL);
	b = answer(lysandus, second, NULL);
	g_assert_true((a == LF_MARKET_STATUS_OK) != (b == LF_MARKET_STATUS_OK));
	g_assert_cmpuint(lf_server_market_get_listing_count(market, NULL), ==, 0);
	/* every coin is somewhere: the purses and the house's cut */
	total = purse(wren) + purse(brisienna) + purse(lysandus) +
	        lf_server_market_get_house_balance(market, "region-3");
	g_assert_cmpint(total, ==, 50 + 500 + 500);
	g_assert_cmpint(purse(a == LF_MARKET_STATUS_OK ? brisienna : lysandus), ==, 200);
	g_assert_cmpint(purse(a == LF_MARKET_STATUS_OK ? lysandus : brisienna), ==, 500);
	realm_teardown(&realm);
}

/* the steps a crash may repeat at the start: a sold lot whose winner's
 * delivery was written before the house record, and a committed trade
 * whose receiver's delivery was written before the escrow entry went */
static void
test_crash_steps(void)
{
	static const gchar *const escrow_accounts[] = { "wren", NULL };
	Realm realm;
	Player *wren;
	Player *brisienna;
	g_autoptr(LfServerStore) store = NULL;
	g_autoptr(LrgMmoMarket) ledger = NULL;
	g_autoptr(LfMarketItem) sold_item = NULL;
	g_autoptr(LfMarketItem) traded_item = NULL;
	g_autoptr(LfServerMailbox) box = NULL;
	g_autoptr(LfServerDelivery) won = NULL;
	g_autoptr(LfServerDelivery) escrow = NULL;
	g_autoptr(LfServerDelivery) received = NULL;
	g_autoptr(GVariant) realm_section = NULL;
	g_autoptr(GVariant) state_a = NULL;
	g_autoptr(GVariant) state_b = NULL;
	g_autoptr(GVariant) entries = NULL;
	g_autoptr(GVariant) history = NULL;
	g_autoptr(GError) error = NULL;
	const gchar *const traded[] = { "i81", NULL };
	GVariantBuilder listings;
	GVariantDict listing;
	GVariantDict section;
	GVariantDict sections;
	GVariantDict market;
	GVariantDict args;
	guint64 id;
	guint32 count;

	if (!realm_configure(&realm, NULL))
		return;
	store = lf_server_store_new(realm.store, &error);
	g_assert_no_error(error);
	realm_section = lf_server_store_load_realm(store, "Market Realm", &error);
	g_assert_no_error(error);
	ledger = lrg_mmo_market_new(LRG_MMO_STORE(lf_server_store_get_backend(store)));
	lrg_mmo_market_set_clock(ledger, test_clock, &realm, NULL);
	state_a = item_state(8001, LF_ITEM_GROUP_WEAPONS, 1, 10, NULL);
	state_b = item_state(8002, LF_ITEM_GROUP_WEAPONS, 2, 10, NULL);
	sold_item = lf_market_item_new(state_a, "Sold Blade", LF_ITEM_GROUP_WEAPONS, 1, LF_ITEM_TIER_NONE,
	                               "right-hand", 10);
	lf_market_item_set_id(sold_item, "i80");
	traded_item = lf_market_item_new(state_b, "Traded Blade", LF_ITEM_GROUP_WEAPONS, 2, LF_ITEM_TIER_NONE,
	                                 "right-hand", 10);
	lf_market_item_set_id(traded_item, "i81");
	{
		g_autoptr(GBytes) metadata = g_bytes_new_static("x", 1);

		g_assert_true(lrg_mmo_market_mint_item(ledger, "i80", "wren", "item-3-1", metadata, &error));
		g_assert_true(lrg_mmo_market_mint_item(ledger, "i81", "wren", "item-3-2", metadata, &error));
	}
	/* the lot: wren lists, brisienna bids, time runs out, the ledger settles */
	g_assert_true(lrg_mmo_market_grant(ledger, "wren", "coins", 10, "g-wren", &error));
	g_assert_true(lrg_mmo_market_grant(ledger, "brisienna", "coins", 100, "g-bris", &error));
	g_assert_true(lrg_mmo_market_lot_create(ledger, "wren", "l80", "i80", "house-region-5", 20, 0, 1, 50,
	                                        3600, &error));
	g_assert_true(lrg_mmo_market_lot_bid(ledger, "brisienna", "l80", 40, "b-bris", &error));
	realm.now += 7200;
	g_assert_true(lrg_mmo_market_lot_settle(ledger, "l80", &error));
	/* the trade: the exchange committed */
	g_assert_true(lrg_mmo_market_exchange(ledger, "wren", traded, 0, "brisienna", NULL, 0, "x-1", &error));
	g_assert_no_error(error);

	/* the house still lists the lot (written before the settle) */
	g_variant_dict_init(&listing, NULL);
	g_variant_dict_insert(&listing, "lot", "s", "l80");
	g_variant_dict_insert(&listing, "seller", "s", "wren");
	g_variant_dict_insert(&listing, "seller-name", "s", "Wren");
	g_variant_dict_insert_value(&listing, "item", lf_market_item_to_variant(sold_item));
	g_variant_dict_insert(&listing, "minimum", "x", (gint64)20);
	g_variant_dict_insert(&listing, "buyout", "x", (gint64)0);
	g_variant_dict_insert(&listing, "deposit", "x", (gint64)1);
	g_variant_dict_insert(&listing, "cut", "u", (guint32)50);
	g_variant_dict_insert(&listing, "created", "x", realm.now - 7200);
	g_variant_dict_insert(&listing, "expiry", "x", realm.now - 3600);
	g_variant_dict_insert(&listing, "bidder", "s", "brisienna");
	g_variant_dict_insert(&listing, "bid", "x", (gint64)40);
	g_variant_dict_insert(&listing, "pending", "b", FALSE);
	g_variant_builder_init(&listings, G_VARIANT_TYPE("aa{sv}"));
	g_variant_builder_add_value(&listings, g_variant_dict_end(&listing));
	g_variant_dict_init(&sections, NULL);
	g_variant_dict_init(&section, NULL);
	g_variant_dict_insert_value(&section, "entries", g_variant_builder_end(&listings));
	g_variant_dict_insert_value(&sections, "listings", g_variant_dict_end(&section));
	g_assert_true(lf_server_store_save_record(store, LF_SERVER_RECORD_HOUSE, "region-5",
	                                            g_variant_dict_end(&sections), &error));
	/* written before the crash: the winner's delivery, the receiver's
	 * delivery; still there: the giver's escrow entry and the index */
	box = lf_server_mailbox_new(store);
	won = lf_server_delivery_new(LF_MARKET_DELIVERY_WON, sold_item, 40, "wren", "region-5", "won");
	g_assert_cmpuint(lf_server_delivery_queue_deliver(LF_SERVER_DELIVERY_QUEUE(box), "brisienna", won,
	                                                  &error), !=, 0);
	received = lf_server_delivery_new(LF_MARKET_DELIVERY_TRADE, traded_item, 0, "wren", "", "traded");
	g_assert_cmpuint(lf_server_delivery_queue_deliver(LF_SERVER_DELIVERY_QUEUE(box), "brisienna", received,
	                                                  &error), !=, 0);
	escrow = lf_server_delivery_new(LF_MARKET_DELIVERY_ESCROW, traded_item, 0, NULL, "", "held");
	lf_server_delivery_set_trade(escrow, 3);
	g_assert_cmpuint(lf_server_delivery_queue_deliver(LF_SERVER_DELIVERY_QUEUE(box), "wren", escrow,
	                                                  &error), !=, 0);
	g_variant_dict_init(&market, NULL);
	g_variant_dict_insert(&market, "next-lot", "t", (guint64)100);
	g_variant_dict_insert(&market, "next-item", "t", (guint64)100);
	g_variant_dict_insert(&market, "next-trade", "t", (guint64)100);
	g_variant_dict_insert_value(&market, "escrow", g_variant_new_strv(escrow_accounts, -1));
	g_assert_true(lf_server_store_save_realm_section(store, "market", g_variant_dict_end(&market), &error));
	g_assert_no_error(error);
	g_clear_object(&box);
	g_clear_object(&ledger);
	g_clear_object(&store);

	/* the start finishes both, writing nothing twice */
	start_server(&realm);
	g_assert_cmpuint(lf_server_market_get_listing_count(lf_server_get_market(realm.server), NULL), ==, 0);
	brisienna = player_new(&realm, "brisienna", "Brisienna", 11.0);
	entries = mailbox(brisienna);
	g_assert_cmpuint(g_variant_n_children(entries), ==, 2);
	g_assert_true(find_entry(entries, LF_MARKET_DELIVERY_WON, &id, NULL));
	g_assert_cmpint(answer(brisienna, lf_online_market_collect(brisienna->market, id, NULL), NULL), ==,
	                LF_MARKET_STATUS_OK);
	g_assert_true(find_entry(entries, LF_MARKET_DELIVERY_TRADE, &id, NULL));
	g_assert_cmpint(answer(brisienna, lf_online_market_collect(brisienna->market, id, NULL), NULL), ==,
	                LF_MARKET_STATUS_OK);
	g_clear_pointer(&entries, g_variant_unref);
	wren = player_new(&realm, "wren", "Wren", 10.0);
	entries = mailbox(wren);
	/* the seller's notice of the sale; no escrow, no second item */
	g_assert_cmpuint(g_variant_n_children(entries), ==, 1);
	g_assert_true(find_entry(entries, LF_MARKET_DELIVERY_SOLD, &id, NULL));
	/* the sale entered the house's history */
	g_variant_dict_init(&args, NULL);
	g_variant_dict_insert(&args, "house", "s", "region-5");
	g_variant_dict_insert(&args, "kind", "s", lf_market_item_get_kind(sold_item));
	g_assert_cmpint(ask(wren, LF_MARKET_ACTION_HISTORY, g_variant_dict_end(&args), &history), ==,
	                LF_MARKET_STATUS_OK);
	g_assert_true(g_variant_lookup(history, "count", "u", &count));
	g_assert_cmpuint(count, ==, 1);
	realm_teardown(&realm);
}

/* ------------------------------------------------------------------ */
/* Without a realm                                                    */

static void
test_rules_templates(void)
{
	g_autoptr(LfItemTemplateTable) table = NULL;
	g_autoptr(LfServerItemRules) rules = NULL;
	g_autoptr(LfItem) dagger = NULL;
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GVariant) lie = NULL;
	g_autoptr(LfMarketItem) item = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *name = NULL;
	GVariantDict dict;

	table = lf_ti_template_table();
	g_assert_nonnull(table);
	rules = lf_server_item_rules_new(table, 100);
	dagger = lf_item_new(table, LF_ITEM_GROUP_WEAPONS, 0, &error);
	g_assert_no_error(error);
	state = lf_item_save_state(dagger);
	/* the templates name it; the client's name and slot are ignored */
	item = lf_server_item_authority_claim_item(LF_SERVER_ITEM_AUTHORITY(rules), "wren", state,
	                                           "Excalibur", "head", &error);
	g_assert_no_error(error);
	name = lf_item_get_name(dagger);
	g_assert_cmpstr(lf_market_item_get_name(item), ==, name);
	g_assert_cmpstr(lf_market_item_get_slot(item), !=, "head");
	g_assert_cmpstr(lf_market_item_get_kind(item), ==, "3:0");
	g_assert_null(lf_market_item_get_id(item));

	/* a state whose template contradicts its group is refused */
	g_variant_dict_init(&dict, state);
	g_variant_dict_insert(&dict, "group-index", "i", (gint32)3);
	lie = g_variant_ref_sink(g_variant_dict_end(&dict));
	g_clear_pointer(&item, lf_market_item_unref);
	item = lf_server_item_authority_claim_item(LF_SERVER_ITEM_AUTHORITY(rules), "wren", lie, NULL, NULL,
	                                           &error);
	g_assert_null(item);
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);

	/* gold claims are bounded */
	g_assert_true(lf_server_item_authority_claim_gold(LF_SERVER_ITEM_AUTHORITY(rules), "wren", 100, &error));
	g_assert_false(lf_server_item_authority_claim_gold(LF_SERVER_ITEM_AUTHORITY(rules), "wren", 101, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
}

static void
test_wire(void)
{
	g_autoptr(GError) error = NULL;
	g_autoptr(GVariant) good = NULL;
	g_autoptr(GBytes) frame = NULL;
	g_autoptr(GVariant) decoded = NULL;
	GVariantDict args;
	guint opcode;
	guint64 sequence;

	/* a market request survives the wire */
	g_variant_dict_init(&args, NULL);
	g_variant_dict_insert(&args, "house", "s", "realm");
	good = g_variant_ref_sink(g_variant_new("(tu@a{sv})", (guint64)9, (guint32)LF_MARKET_ACTION_BROWSE,
	                                        g_variant_dict_end(&args)));
	frame = lf_online_encode(LF_ONLINE_OPCODE_MARKET, 1, good, &error);
	g_assert_no_error(error);
	decoded = lf_online_decode(frame, TRUE, &opcode, &sequence, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(opcode, ==, LF_ONLINE_OPCODE_MARKET);
	g_assert_true(g_variant_equal(decoded, good));
	/* a client cannot send server messages */
	g_clear_pointer(&decoded, g_variant_unref);
	g_assert_false(lf_online_opcode_is_from_client(LF_ONLINE_OPCODE_MARKET_REPLY));
	g_assert_true(lf_online_opcode_is_from_client(LF_ONLINE_OPCODE_TRADE));

#define REFUSED(op, text) \
	G_STMT_START { \
		g_autoptr(GVariant) bad = g_variant_parse(NULL, text, NULL, NULL, &error); \
		g_assert_no_error(error); \
		g_assert_false(lf_online_validate(op, bad, &error)); \
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA); \
		g_clear_error(&error); \
	} G_STMT_END

	REFUSED(LF_ONLINE_OPCODE_MARKET, "(uint64 0, uint32 0, @a{sv} {})");
	REFUSED(LF_ONLINE_OPCODE_MARKET, "(uint64 1, uint32 12, @a{sv} {})");
	REFUSED(LF_ONLINE_OPCODE_MARKET, "(uint64 1, uint32 99, @a{sv} {})");
	REFUSED(LF_ONLINE_OPCODE_MARKET, "(uint64 1, uint32 0, {'bad key!': <1>})");
	REFUSED(LF_ONLINE_OPCODE_MARKET, "(uint64 1, uint32 0, {'x': <<<<<<<<<<1>>>>>>>>>>})");
	REFUSED(LF_ONLINE_OPCODE_TRADE, "(uint32 9, '', int64 0, @a{sv} {})");
	REFUSED(LF_ONLINE_OPCODE_TRADE, "(uint32 0, '../x', int64 0, @a{sv} {})");
	REFUSED(LF_ONLINE_OPCODE_TRADE, "(uint32 5, '', int64 -1, @a{sv} {})");
	REFUSED(LF_ONLINE_OPCODE_TRADE, "(uint32 5, '', int64 1000000000001, @a{sv} {})");
	REFUSED(LF_ONLINE_OPCODE_MARKET_REPLY, "(uint64 1, uint32 0, uint32 11, @a{sv} {})");
	REFUSED(LF_ONLINE_OPCODE_TRADE_STATE,
	        "(uint64 1, uint32 6, '', '', int64 0, @a(sa{sv}) [], int64 0, @a(sa{sv}) [], false, false, '')");
	REFUSED(LF_ONLINE_OPCODE_TRADE_STATE,
	        "(uint64 1, uint32 3, '', '', int64 -5, @a(sa{sv}) [], int64 0, @a(sa{sv}) [], false, false, '')");
#undef REFUSED
}

static void
test_arithmetic(void)
{
	gint region;
	g_autofree gchar *house = NULL;
	g_autofree gchar *ring = NULL;
	g_autofree gchar *none = NULL;

	/* deposits: per mille of the minimum, rounded up, a floor, the duration factor */
	g_assert_cmpint(lf_server_market_compute_deposit(100, LF_MARKET_DURATION_SHORT, 20, 1), ==, 2);
	g_assert_cmpint(lf_server_market_compute_deposit(101, LF_MARKET_DURATION_SHORT, 20, 1), ==, 3);
	g_assert_cmpint(lf_server_market_compute_deposit(10, LF_MARKET_DURATION_SHORT, 20, 1), ==, 1);
	g_assert_cmpint(lf_server_market_compute_deposit(10, LF_MARKET_DURATION_SHORT, 20, 0), ==, 1);
	g_assert_cmpint(lf_server_market_compute_deposit(1000, LF_MARKET_DURATION_MEDIUM, 20, 1), ==, 40);
	g_assert_cmpint(lf_server_market_compute_deposit(1000, LF_MARKET_DURATION_LONG, 20, 1), ==, 80);
	g_assert_cmpint(lf_server_market_compute_deposit(5000, LF_MARKET_DURATION_SHORT, 0, 7), ==, 7);
	g_assert_cmpint(lf_server_market_compute_deposit(0, LF_MARKET_DURATION_SHORT, 20, 1), ==, 0);
	g_assert_cmpint(lf_server_market_compute_deposit(G_GINT64_CONSTANT(4000000000), LF_MARKET_DURATION_LONG,
	                                                 1000, 1), ==, G_GINT64_CONSTANT(16000000000));
	/* cuts: per mille, rounded down */
	g_assert_cmpint(lrg_mmo_market_lot_cut(400, 50), ==, 20);
	g_assert_cmpint(lrg_mmo_market_lot_cut(350, 75), ==, 26);
	g_assert_cmpint(lrg_mmo_market_lot_cut(19, 50), ==, 0);
	g_assert_cmpuint(lf_market_duration_get_seconds(LF_MARKET_DURATION_LONG), ==, 48 * 3600);
	/* house ids and slot classes */
	g_assert_true(lf_market_house_is_valid("realm", &region));
	g_assert_cmpint(region, ==, -1);
	g_assert_true(lf_market_house_is_valid("region-61", &region));
	g_assert_cmpint(region, ==, 61);
	g_assert_false(lf_market_house_is_valid("region-62", NULL));
	g_assert_false(lf_market_house_is_valid("region-", NULL));
	g_assert_false(lf_market_house_is_valid("region-1x", NULL));
	g_assert_false(lf_market_house_is_valid(NULL, NULL));
	house = lf_market_house_for_region(17);
	g_assert_cmpstr(house, ==, "region-17");
	ring = lf_market_slot_class("ring1");
	g_assert_cmpstr(ring, ==, "ring");
	none = lf_market_slot_class(NULL);
	g_assert_cmpstr(none, ==, "none");
}

/* ------------------------------------------------------------------ */
/* The gaps unit (G4): buy orders and bulk listings                   */

/* an item state with a stack of @stack */
static GVariant *
stack_state(
	guint64 uid,
	gint    group,
	gint    group_index,
	gint    value,
	gint    stack
){
	g_autoptr(GVariant) single = NULL;
	GVariantDict dict;

	single = item_state(uid, group, group_index, value, NULL);
	g_variant_dict_init(&dict, single);
	g_variant_dict_insert(&dict, "stack", "i", (gint32)stack);
	return g_variant_ref_sink(g_variant_dict_end(&dict));
}

/* posts a buy order; the order id in @order ("" when nothing stands),
 * the units bought at once in @bought */
static LfMarketStatus
post_order(
	Player       *player,
	const gchar  *house,
	const gchar  *kind,
	gint64        unit_price,
	guint         units,
	gchar       **order,
	guint        *bought
){
	g_autoptr(GVariant) body = NULL;
	LfMarketStatus status;
	guint32 count;

	status = answer(player, lf_online_market_post_order(player->market, house, kind, "Wanted thing", unit_price,
	                                                    units, LF_MARKET_DURATION_SHORT), &body);
	if (status == LF_MARKET_STATUS_OK) {
		if (order != NULL)
			g_assert_true(g_variant_lookup(body, "order", "s", order));
		g_assert_true(g_variant_lookup(body, "bought", "u", &count));
		if (bought != NULL)
			*bought = count;
	}
	return status;
}

/* the house's orders: how many, the first one's units left */
static guint
orders_of(
	Player      *player,
	const gchar *house,
	guint       *first_units
){
	g_autoptr(GVariant) body = NULL;
	g_autoptr(GVariant) orders = NULL;

	g_assert_cmpint(answer(player, lf_online_market_orders(player->market, house, NULL, 0), &body), ==,
	                LF_MARKET_STATUS_OK);
	orders = g_variant_lookup_value(body, "orders", G_VARIANT_TYPE("aa{sv}"));
	g_assert_nonnull(orders);
	if (first_units != NULL && g_variant_n_children(orders) > 0) {
		g_autoptr(GVariant) first = g_variant_get_child_value(orders, 0);
		guint32 units;

		g_assert_true(g_variant_lookup(first, "units", "u", &units));
		*first_units = units;
	}
	return (guint)g_variant_n_children(orders);
}

static LfMarketStatus
fill(
	Player      *player,
	const gchar *house,
	const gchar *order,
	GVariant    *state
){
	return answer(player, lf_online_market_fill(player->market, house, order, state, "Steel Longsword",
	                                            "right-hand", NULL), NULL);
}

/* the count of entries of @kind */
static guint
count_entries(
	GVariant             *entries,
	LfMarketDeliveryKind  kind
){
	GVariantIter iter;
	GVariant *entry;
	guint count;

	count = 0;
	g_variant_iter_init(&iter, entries);
	while ((entry = g_variant_iter_next_value(&iter)) != NULL) {
		guint32 found;

		if (g_variant_lookup(entry, "kind", "u", &found) && found == (guint32)kind)
			count++;
		g_variant_unref(entry);
	}
	return count;
}

static void
test_buy_orders(void)
{
	Realm realm;
	Player *wren;
	Player *brisienna;
	LfServerMarket *market;
	g_autoptr(GVariant) sword_a = NULL;
	g_autoptr(GVariant) sword_b = NULL;
	g_autoptr(GVariant) sword_c = NULL;
	g_autoptr(GVariant) dagger = NULL;
	g_autoptr(GVariant) bundle = NULL;
	g_autoptr(GVariant) entries = NULL;
	g_autoptr(GVariant) body = NULL;
	g_autoptr(GVariant) mine = NULL;
	g_autofree gchar *order = NULL;
	g_autofree gchar *late = NULL;
	g_autofree gchar *lot = NULL;
	guint units;
	guint bought;

	if (!realm_setup(&realm, NULL))
		return;
	market = lf_server_get_market(realm.server);
	wren = player_new(&realm, "wren", "Wren", 10.0);
	brisienna = player_new(&realm, "brisienna", "Brisienna", 11.0);
	deposit(wren, 10);
	deposit(brisienna, 1000);

	/* refusals: a bad kind, no units, a purse that cannot hold it */
	g_assert_cmpint(post_order(brisienna, "region-17", "sword", 50, 3, NULL, NULL), ==, LF_MARKET_STATUS_INVALID);
	g_assert_cmpint(post_order(brisienna, "region-17", "3:5", 50, 0, NULL, NULL), ==, LF_MARKET_STATUS_INVALID);
	g_assert_cmpint(post_order(brisienna, "region-17", "3:5", 5, 1000, NULL, NULL), ==,
	                LF_MARKET_STATUS_INSUFFICIENT);
	g_assert_cmpint(purse(brisienna), ==, 1000);

	/* a standing order: 3 at 50, 150 escrowed */
	g_assert_cmpint(post_order(brisienna, "region-17", "3:5", 50, 3, &order, &bought), ==, LF_MARKET_STATUS_OK);
	g_assert_cmpuint(bought, ==, 0);
	g_assert_cmpstr(order, !=, "");
	g_assert_cmpint(purse(brisienna), ==, 850);
	g_assert_cmpuint(orders_of(wren, "region-17", &units), ==, 1);
	g_assert_cmpuint(units, ==, 3);
	g_assert_cmpuint(orders_of(wren, "region-18", NULL), ==, 0);
	g_assert_cmpint(ask(brisienna, LF_MARKET_ACTION_MINE, NULL, &body), ==, LF_MARKET_STATUS_OK);
	mine = g_variant_lookup_value(body, "orders", G_VARIANT_TYPE("aa{sv}"));
	g_assert_cmpuint(g_variant_n_children(mine), ==, 1);

	/* fills: never one's own, the kind it wants, no more than it wants */
	sword_a = item_state(5001, LF_ITEM_GROUP_WEAPONS, 5, 40, NULL);
	sword_b = item_state(5002, LF_ITEM_GROUP_WEAPONS, 5, 40, NULL);
	sword_c = item_state(5003, LF_ITEM_GROUP_WEAPONS, 5, 40, NULL);
	dagger = item_state(5004, LF_ITEM_GROUP_WEAPONS, 6, 40, NULL);
	bundle = stack_state(5005, LF_ITEM_GROUP_WEAPONS, 5, 40, 4);
	g_assert_cmpint(fill(brisienna, "region-17", order, sword_a), ==, LF_MARKET_STATUS_DENIED);
	g_assert_cmpint(fill(wren, "region-17", order, dagger), ==, LF_MARKET_STATUS_ITEM);
	g_assert_cmpint(fill(wren, "region-17", order, bundle), ==, LF_MARKET_STATUS_LIMIT);
	g_assert_cmpint(fill(wren, "region-17", "b999", sword_a), ==, LF_MARKET_STATUS_NOT_FOUND);
	/* the sale: 50 less the 5 % cut of 2 */
	g_assert_cmpint(fill(wren, "region-17", order, sword_a), ==, LF_MARKET_STATUS_OK);
	g_assert_cmpint(purse(wren), ==, 10 + 48);
	g_assert_cmpint(lf_server_market_get_house_balance(market, "region-17"), ==, 2);
	g_assert_cmpuint(orders_of(wren, "region-17", &units), ==, 1);
	g_assert_cmpuint(units, ==, 2);
	/* a listing at or under the order's price sells into it at once */
	g_assert_cmpint(sell(wren, "region-17", sword_b, "Steel Longsword", "right-hand", 30, 0, &lot), ==,
	                LF_MARKET_STATUS_OK);
	g_assert_cmpstr(lot, ==, "");
	g_clear_pointer(&lot, g_free);
	g_assert_cmpint(purse(wren), ==, 58 + 48);
	g_assert_cmpuint(lf_server_market_get_listing_count(market, "region-17"), ==, 0);
	/* one over it is listed as usual (deposit 2) */
	g_assert_cmpint(sell(wren, "region-17", sword_c, "Steel Longsword", "right-hand", 60, 0, &lot), ==,
	                LF_MARKET_STATUS_OK);
	g_assert_cmpstr(lot, !=, "");
	g_assert_cmpint(purse(wren), ==, 106 - 2);
	g_assert_cmpuint(lf_server_market_get_listing_count(market, "region-17"), ==, 1);

	entries = mailbox(brisienna);
	g_assert_cmpuint(count_entries(entries, LF_MARKET_DELIVERY_BOUGHT), ==, 2);
	g_clear_pointer(&entries, g_variant_unref);
	entries = mailbox(wren);
	g_assert_cmpuint(count_entries(entries, LF_MARKET_DELIVERY_SOLD), ==, 2);
	g_clear_pointer(&entries, g_variant_unref);

	/* withdrawn: the unit not bought gives 50 back, and a notice */
	g_assert_cmpint(answer(wren, lf_online_market_cancel_order(wren->market, "region-17", order), NULL), ==,
	                LF_MARKET_STATUS_DENIED);
	g_assert_cmpint(answer(brisienna, lf_online_market_cancel_order(brisienna->market, "region-17", order),
	                       NULL), ==, LF_MARKET_STATUS_OK);
	g_assert_cmpint(purse(brisienna), ==, 900);
	g_assert_cmpuint(orders_of(wren, "region-17", NULL), ==, 0);
	entries = mailbox(brisienna);
	g_assert_cmpuint(count_entries(entries, LF_MARKET_DELIVERY_ORDER_CLOSED), ==, 1);
	g_clear_pointer(&entries, g_variant_unref);

	/* an order whose time runs out gives its coins back at the sweep */
	g_assert_cmpint(post_order(brisienna, "realm", "3:9", 10, 1, &late, NULL), ==, LF_MARKET_STATUS_OK);
	g_assert_cmpint(purse(brisienna), ==, 890);
	realm.now += 12 * 3600 + 1;
	g_assert_cmpuint(lf_server_market_sweep(market), >=, 1);
	g_assert_cmpint(purse(brisienna), ==, 900);
	g_assert_cmpuint(orders_of(brisienna, "realm", NULL), ==, 0);
	realm_teardown(&realm);
}

static void
test_bulk_listings(void)
{
	Realm realm;
	Player *wren;
	Player *brisienna;
	Player *cyndassa;
	LfServerMarket *market;
	g_autoptr(GVariant) arrows = NULL;
	g_autoptr(GVariant) more = NULL;
	g_autoptr(GVariant) body = NULL;
	g_autoptr(GVariant) entries = NULL;
	g_autofree gchar *lot = NULL;
	g_autofree gchar *rest = NULL;
	g_autofree gchar *order = NULL;
	GVariantDict args;
	guint32 count;
	guint32 filled;
	guint bought;
	guint64 id;

	if (!realm_setup(&realm, NULL))
		return;
	market = lf_server_get_market(realm.server);
	wren = player_new(&realm, "wren", "Wren", 10.0);
	brisienna = player_new(&realm, "brisienna", "Brisienna", 11.0);
	cyndassa = player_new(&realm, "cyndassa", "Cyndassa", 12.0);
	deposit(wren, 100);
	deposit(brisienna, 1000);
	deposit(cyndassa, 100);

	/* ten arrows at 2 a unit: the deposit is the stack's (20 -> 1) */
	arrows = stack_state(6001, LF_ITEM_GROUP_WEAPONS, 18, 1, 10);
	g_assert_cmpint(answer(wren, lf_online_market_sell_bulk(wren->market, "region-17", arrows, "Arrow", "none",
	                       2, LF_MARKET_DURATION_SHORT, NULL), &body), ==, LF_MARKET_STATUS_OK);
	g_assert_true(g_variant_lookup(body, "lot", "s", &lot));
	g_assert_cmpint(purse(wren), ==, 99);
	/* a bulk listing takes no bids and no buy-out price */
	g_assert_cmpint(bid(brisienna, "region-17", lot, 30), ==, LF_MARKET_STATUS_DENIED);
	g_clear_pointer(&body, g_variant_unref);
	g_assert_cmpint(answer(wren, lf_online_market_request(wren->market, LF_MARKET_ACTION_SELL, NULL), &body), ==,
	                LF_MARKET_STATUS_NOT_FOUND);
	g_clear_pointer(&body, g_variant_unref);
	/* four bought: 8 paid, the stack split */
	g_assert_cmpint(answer(brisienna, lf_online_market_buy_units(brisienna->market, "region-17", lot, 11), NULL),
	                ==, LF_MARKET_STATUS_INVALID);
	g_assert_cmpint(answer(brisienna, lf_online_market_buy_units(brisienna->market, "region-17", lot, 4), NULL),
	                ==, LF_MARKET_STATUS_OK);
	g_assert_cmpint(purse(brisienna), ==, 992);
	g_assert_cmpint(purse(wren), ==, 107);
	g_assert_cmpuint(lf_server_market_get_listing_count(market, "region-17"), ==, 1);
	entries = mailbox(brisienna);
	g_assert_true(find_entry(entries, LF_MARKET_DELIVERY_WON, &id, NULL));
	g_assert_cmpint(answer(brisienna, lf_online_market_collect(brisienna->market, id, NULL), &body), ==,
	                LF_MARKET_STATUS_OK);
	{
		g_autoptr(GVariant) entry = NULL;
		g_autoptr(GVariant) item = NULL;
		g_autoptr(GVariant) state = NULL;
		gint32 stack;

		entry = g_variant_lookup_value(body, "entry", G_VARIANT_TYPE_VARDICT);
		item = g_variant_lookup_value(entry, "item", G_VARIANT_TYPE_VARDICT);
		state = g_variant_lookup_value(item, "state", G_VARIANT_TYPE_VARDICT);
		g_assert_true(g_variant_lookup(state, "stack", "i", &stack));
		g_assert_cmpint(stack, ==, 4);
	}
	g_clear_pointer(&body, g_variant_unref);
	g_clear_pointer(&entries, g_variant_unref);

	/* a buy order for ten at 3 first buys the six left at 2 */
	g_assert_cmpint(post_order(brisienna, "region-17", "3:18", 3, 10, &order, &bought), ==, LF_MARKET_STATUS_OK);
	g_assert_cmpuint(bought, ==, 6);
	g_assert_cmpstr(order, !=, "");
	/* 12 for the six, 12 escrowed for the four still wanted */
	g_assert_cmpint(purse(brisienna), ==, 992 - 12 - 12);
	/* sold out: the deposit back */
	g_assert_cmpint(purse(wren), ==, 107 + 12 + 1);
	g_assert_cmpuint(lf_server_market_get_listing_count(market, "region-17"), ==, 0);

	/* a bulk listing of five at 1: the order takes four at 3, one is listed */
	more = stack_state(6002, LF_ITEM_GROUP_WEAPONS, 18, 1, 5);
	g_assert_cmpint(answer(cyndassa, lf_online_market_sell_bulk(cyndassa->market, "region-17", more, "Arrow",
	                       "none", 1, LF_MARKET_DURATION_SHORT, NULL), &body), ==, LF_MARKET_STATUS_OK);
	g_assert_true(g_variant_lookup(body, "filled", "u", &filled));
	g_assert_cmpuint(filled, ==, 4);
	g_assert_true(g_variant_lookup(body, "lot", "s", &rest));
	g_assert_cmpstr(rest, !=, "");
	g_clear_pointer(&body, g_variant_unref);
	g_assert_cmpint(purse(cyndassa), ==, 100 - 1 + 12);
	g_assert_cmpuint(lf_server_market_get_listing_count(market, "region-17"), ==, 1);
	g_assert_cmpuint(orders_of(cyndassa, "region-17", NULL), ==, 0);
	entries = mailbox(brisienna);
	g_assert_cmpuint(count_entries(entries, LF_MARKET_DELIVERY_BOUGHT), ==, 1);
	g_assert_cmpuint(count_entries(entries, LF_MARKET_DELIVERY_WON), ==, 1);

	/* the history keeps every sale by the unit price */
	g_variant_dict_init(&args, NULL);
	g_variant_dict_insert(&args, "house", "s", "region-17");
	g_variant_dict_insert(&args, "kind", "s", "3:18");
	g_assert_cmpint(ask(wren, LF_MARKET_ACTION_HISTORY, g_variant_dict_end(&args), &body), ==,
	                LF_MARKET_STATUS_OK);
	g_assert_true(g_variant_lookup(body, "count", "u", &count));
	g_assert_cmpuint(count, ==, 3);
	g_clear_pointer(&body, g_variant_unref);

	/* the rest withdrawn comes back whole */
	g_assert_cmpint(answer(cyndassa, lf_online_market_lot_request(cyndassa->market, LF_MARKET_ACTION_CANCEL,
	                       "region-17", rest), NULL), ==, LF_MARKET_STATUS_OK);
	g_clear_pointer(&entries, g_variant_unref);
	entries = mailbox(cyndassa);
	g_assert_true(find_entry(entries, LF_MARKET_DELIVERY_RETURNED, &id, NULL));

	/* a restart keeps nothing open twice */
	stop_server(&realm);
	g_ptr_array_set_size(realm.players, 0);
	start_server(&realm);
	g_assert_cmpuint(lf_server_market_get_listing_count(lf_server_get_market(realm.server), NULL), ==, 0);
	realm_teardown(&realm);
}

/* a crash between a fill's record and its end: the start finishes a fill
 * the ledger made and returns one it did not */
static void
test_order_reconcile(void)
{
	Realm realm;
	Player *wren;
	Player *brisienna;
	g_autoptr(LfServerStore) store = NULL;
	g_autoptr(LrgMmoMarket) ledger = NULL;
	g_autoptr(LfMarketItem) done = NULL;
	g_autoptr(LfMarketItem) cut = NULL;
	g_autoptr(GVariant) realm_section = NULL;
	g_autoptr(GVariant) state_a = NULL;
	g_autoptr(GVariant) state_b = NULL;
	g_autoptr(GVariant) entries = NULL;
	g_autoptr(GError) error = NULL;
	GVariantBuilder orders;
	GVariantBuilder fills;
	GVariantDict order;
	GVariantDict entry;
	GVariantDict section;
	GVariantDict sections;
	guint i;
	guint units;

	if (!realm_configure(&realm, NULL))
		return;
	store = lf_server_store_new(realm.store, &error);
	g_assert_no_error(error);
	realm_section = lf_server_store_load_realm(store, "Market Realm", &error);
	g_assert_no_error(error);
	ledger = lrg_mmo_market_new(LRG_MMO_STORE(lf_server_store_get_backend(store)));
	lrg_mmo_market_set_clock(ledger, test_clock, &realm, NULL);
	state_a = item_state(7001, LF_ITEM_GROUP_WEAPONS, 5, 40, NULL);
	state_b = item_state(7002, LF_ITEM_GROUP_WEAPONS, 5, 40, NULL);
	done = lf_market_item_new(state_a, "Done Blade", LF_ITEM_GROUP_WEAPONS, 5, LF_ITEM_TIER_NONE, "right-hand", 40);
	lf_market_item_set_id(done, "i70");
	cut = lf_market_item_new(state_b, "Cut Blade", LF_ITEM_GROUP_WEAPONS, 5, LF_ITEM_TIER_NONE, "right-hand", 40);
	lf_market_item_set_id(cut, "i71");
	{
		g_autoptr(GBytes) metadata = g_bytes_new_static("x", 1);

		g_assert_true(lrg_mmo_market_grant(ledger, "brisienna", "coins", 100, "fund", &error));
		g_assert_true(lrg_mmo_market_buy_order_create(ledger, "brisienna", "b50", "house-region-5", 30, 3, 50,
		                                              3600, &error));
		g_assert_true(lrg_mmo_market_mint_item(ledger, "i70", "wren", "item-3-5", metadata, &error));
		g_assert_true(lrg_mmo_market_mint_item(ledger, "i71", "wren", "item-3-5", metadata, &error));
		/* the ledger made the first fill; the second never reached it */
		g_assert_true(lrg_mmo_market_buy_order_fill(ledger, "wren", "b50", "i70", 1, "fill-a", &error));
	}
	g_variant_dict_init(&order, NULL);
	g_variant_dict_insert(&order, "order", "s", "b50");
	g_variant_dict_insert(&order, "buyer", "s", "brisienna");
	g_variant_dict_insert(&order, "buyer-name", "s", "Brisienna");
	g_variant_dict_insert(&order, "kind", "s", "3:5");
	g_variant_dict_insert(&order, "name", "s", "Blade");
	g_variant_dict_insert(&order, "unit-price", "x", (gint64)30);
	g_variant_dict_insert(&order, "units", "u", (guint32)3);
	g_variant_dict_insert(&order, "bought", "u", (guint32)0);
	g_variant_dict_insert(&order, "cut", "u", (guint32)50);
	g_variant_dict_insert(&order, "created", "x", realm.now);
	g_variant_dict_insert(&order, "expiry", "x", realm.now + 3600);
	g_variant_dict_insert(&order, "pending", "b", FALSE);
	g_variant_builder_init(&orders, G_VARIANT_TYPE("aa{sv}"));
	g_variant_builder_add_value(&orders, g_variant_dict_end(&order));
	g_variant_builder_init(&fills, G_VARIANT_TYPE("aa{sv}"));
	for (i = 0; i < 2; i++) {
		g_variant_dict_init(&entry, NULL);
		g_variant_dict_insert(&entry, "order", "s", "b50");
		g_variant_dict_insert(&entry, "seller", "s", "wren");
		g_variant_dict_insert(&entry, "buyer", "s", "brisienna");
		g_variant_dict_insert(&entry, "unit-price", "x", (gint64)30);
		g_variant_dict_insert_value(&entry, "item", lf_market_item_to_variant(i == 0 ? done : cut));
		g_variant_dict_insert(&entry, "source", "s", "");
		g_variant_dict_insert(&entry, "operation", "s", i == 0 ? "fill-a" : "fill-b");
		g_variant_builder_add_value(&fills, g_variant_dict_end(&entry));
	}
	g_variant_dict_init(&sections, NULL);
	g_variant_dict_init(&section, NULL);
	g_variant_dict_insert_value(&section, "entries", g_variant_builder_end(&orders));
	g_variant_dict_insert_value(&section, "fills", g_variant_builder_end(&fills));
	g_variant_dict_insert_value(&sections, "orders", g_variant_dict_end(&section));
	g_assert_true(lf_server_store_save_record(store, LF_SERVER_RECORD_HOUSE, "region-5",
	                                            g_variant_dict_end(&sections), &error));
	g_assert_no_error(error);
	g_clear_object(&ledger);
	g_clear_object(&store);

	start_server(&realm);
	wren = player_new(&realm, "wren", "Wren", 10.0);
	brisienna = player_new(&realm, "brisienna", "Brisienna", 11.0);
	entries = mailbox(brisienna);
	g_assert_cmpuint(count_entries(entries, LF_MARKET_DELIVERY_BOUGHT), ==, 1);
	g_clear_pointer(&entries, g_variant_unref);
	entries = mailbox(wren);
	g_assert_cmpuint(count_entries(entries, LF_MARKET_DELIVERY_RETURNED), ==, 1);
	g_assert_cmpuint(count_entries(entries, LF_MARKET_DELIVERY_SOLD), ==, 1);
	/* the order stands for the two units not bought */
	g_assert_cmpuint(orders_of(wren, "region-5", &units), ==, 1);
	g_assert_cmpuint(units, ==, 2);
	/* the escrow of three less one paid 30 - cut 1 */
	g_assert_cmpint(purse(wren), ==, 29);
	realm_teardown(&realm);
}

int
main(
	int    argc,
	char **argv
){
	/* the isolated data dirs hold no GSettings schemas: GIO's desktop
	 * proxy resolver would abort; a test realm needs no proxy */
	g_setenv("GIO_USE_PROXY_RESOLVER", "dummy", TRUE);
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/online/market/arithmetic", test_arithmetic);
	g_test_add_func("/online/market/wire", test_wire);
	g_test_add_func("/online/market/rules-templates", test_rules_templates);
	g_test_add_func("/online/market/purse", test_purse);
	g_test_add_func("/online/market/trade-swap", test_trade_swap);
	g_test_add_func("/online/market/trade-cancel", test_trade_cancel);
	g_test_add_func("/online/market/trade-disconnect", test_trade_disconnect);
	g_test_add_func("/online/market/auction-flow", test_auction_flow);
	g_test_add_func("/online/market/auction-expiry", test_auction_expiry);
	g_test_add_func("/online/market/houses", test_houses);
	g_test_add_func("/online/market/search", test_search);
	g_test_add_func("/online/market/abuse", test_abuse);
	g_test_add_func("/online/market/rate-limit", test_rate_limit);
	g_test_add_func("/online/market/reconcile", test_reconcile);
	g_test_add_func("/online/market/intents", test_intents);
	g_test_add_func("/online/market/resolve", test_resolve);
	g_test_add_func("/online/market/concurrent-bids", test_concurrent_bids);
	g_test_add_func("/online/market/crash-steps", test_crash_steps);
	g_test_add_func("/online/market/buy-orders", test_buy_orders);
	g_test_add_func("/online/market/bulk-listings", test_bulk_listings);
	g_test_add_func("/online/market/order-reconcile", test_order_reconcile);
	return g_test_run();
}
