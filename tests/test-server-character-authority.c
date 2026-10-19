/*
 * test-server-character-authority.c - M17's realm characters as the
 *                                     market's and crafting's item
 *                                     authority; the once-only crafts
 *                                     import (M18 integration)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hermetic, like test-online-market.c: a TLS realm on 127.0.0.1 in a
 * temporary directory, registered players through LfOnlineClient,
 * LfOnlineMarket and LfOnlineCrafting in the same process.
 *
 * What is checked:
 *   - an imported realm character lists an item it holds (taken from its
 *     inventory, the market item made from the realm's state), and is
 *     refused one it does not hold or wears; its gold deposits come out
 *     of the realm gold (refused when short), withdrawals go back in;
 *   - a bought item collected goes into the buyer's realm character;
 *   - an account that never imported keeps U18.1's rules (the game's
 *     pack and gold);
 *   - the crafts import: accepted once with its professions and bag,
 *     a second one, a lie (an unknown material, a specialisation the
 *     game has not, no state at all), professions begun online and a
 *     guest refused; then
 *     material deposits come out of the realm character's materials
 *     (refused when short) and withdrawals go back in.
 */

#include <librefall.h>
#include <libregnum.h>

#include <string.h>
#include <glib/gstdio.h>

#include "online/lf-server-world-private.h"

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
	LfOnlineCrafting *crafting;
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
	g_clear_object(&player->crafting);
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
	realm->dir = g_dir_make_tmp("lf-authority-XXXXXX", &error);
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
	             "tls-certificate", realm->cert, "tls-key", realm->key, "realm-name", "Authority Realm",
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

/* craft replies share the table: their ids never meet the market's */
static void
on_craft_reply(
	LfOnlineCrafting *crafting,
	guint64           request,
	gint              action,
	gint              status,
	GVariant         *body,
	gpointer          user_data
){
	(void)crafting;
	on_reply(NULL, request, action, status, body, user_data);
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
	player->crafting = lf_online_crafting_new(player->client, NULL);
	g_signal_connect(player->crafting, "reply", G_CALLBACK(on_craft_reply), player);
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



static void
deposit_status(
	Player         *player,
	gint64          coins,
	LfMarketStatus  wanted
){
	g_assert_cmpint(answer(player, lf_online_market_coins_request(player->market,
	                       LF_MARKET_ACTION_DEPOSIT, coins, NULL), NULL), ==, wanted);
}

/* the realm character's gold, its item count, whether it is imported */
static guint
realm_gold(
	Realm       *realm,
	const gchar *account,
	guint       *items
){
	g_autoptr(GVariant) character = NULL;
	g_autoptr(GVariant) list = NULL;
	guint32 gold;

	character = lf_server_world_get_character(lf_server_get_world(realm->server), account);
	g_assert_nonnull(character);
	g_assert_true(g_variant_lookup(character, "gold", "u", &gold));
	list = g_variant_lookup_value(character, "items", G_VARIANT_TYPE("a(tsyuay)"));
	if (items != NULL)
		*items = list != NULL ? (guint)g_variant_n_children(list) : 0;
	return gold;
}

/* whether the realm character holds an item of @uid */
static gboolean
realm_holds(
	Realm       *realm,
	const gchar *account,
	guint64      uid
){
	g_autoptr(GVariant) character = NULL;
	g_autoptr(GVariant) list = NULL;
	GVariantIter iter;
	GVariant *state;
	gboolean found;

	character = lf_server_world_get_character(lf_server_get_world(realm->server), account);
	list = g_variant_lookup_value(character, "items", G_VARIANT_TYPE("a(tsyuay)"));
	found = FALSE;
	g_variant_iter_init(&iter, list);
	while (g_variant_iter_next(&iter, "(t&syu@ay)", NULL, NULL, NULL, NULL, &state)) {
		g_autoptr(GVariant) bytes = state;
		g_autoptr(GVariant) dict = NULL;
		g_autoptr(GBytes) data = NULL;
		guint64 held;

		data = g_variant_get_data_as_bytes(bytes);
		dict = g_variant_ref_sink(g_variant_new_from_bytes(G_VARIANT_TYPE_VARDICT, data, FALSE));
		if (g_variant_lookup(dict, "uid", "t", &held) && held == uid)
			found = TRUE;
	}
	return found;
}

typedef struct {
	Realm       *realm;
	const gchar *account;
} ImportWait;

static gboolean
imported(gpointer data)
{
	ImportWait *wait;
	g_autoptr(GVariant) character = NULL;
	gboolean done;

	wait = (ImportWait *)data;
	character = lf_server_world_get_character(lf_server_get_world(wait->realm->server), wait->account);
	done = FALSE;
	return character != NULL && g_variant_lookup(character, "imported", "b", &done) && done;
}

/* imports a character with @gold and the items @states into @player's
 * realm character (the world's own import) */
static void
import_character(
	Player    *player,
	guint      gold,
	GVariant **states,
	guint      n_states
){
	GVariantBuilder items;
	guint8 attributes[LF_WORLD_ATTRIBUTES];
	guint8 skills[LF_WORLD_SKILLS];
	ImportWait wait;
	guint i;

	memset(attributes, 50, sizeof(attributes));
	memset(skills, 30, sizeof(skills));
	g_variant_builder_init(&items, G_VARIANT_TYPE("a(syuay)"));
	for (i = 0; i < n_states; i++) {
		g_autoptr(GVariant) normal = NULL;
		g_autoptr(GBytes) bytes = NULL;
		gint32 value;

		g_assert_true(g_variant_lookup(states[i], "value", "i", &value));
		normal = g_variant_get_normal_form(states[i]);
		bytes = g_variant_get_data_as_bytes(normal);
		g_variant_builder_add(&items, "(syu@ay)", "Thing", (guint8)LF_ITEM_TIER_COMMON, (guint32)value,
		                      g_variant_new_from_bytes(G_VARIANT_TYPE_BYTESTRING, bytes, TRUE));
	}
	g_assert_true(lf_online_client_send(player->client, LF_ONLINE_OPCODE_IMPORT,
		g_variant_new("(ssuuuu@ay@ay@a(syuay))", "Imported", "Warrior", (guint32)5, (guint32)50,
		              (guint32)100, (guint32)gold,
		              g_variant_new_fixed_array(G_VARIANT_TYPE_BYTE, attributes, LF_WORLD_ATTRIBUTES, 1),
		              g_variant_new_fixed_array(G_VARIANT_TYPE_BYTE, skills, LF_WORLD_SKILLS, 1),
		              g_variant_builder_end(&items))));
	wait.realm = player->realm;
	wait.account = player->account;
	g_assert_true(run_until(player->realm, imported, &wait, 10.0));
}

/* ------------------------------------------------------------------ */
/* Items and gold                                                     */

static void
test_items_and_gold(void)
{
	Realm realm;
	Player *wren;
	Player *bob;
	Player *carol;
	g_autoptr(GVariant) sword = NULL;
	g_autoptr(GVariant) dagger = NULL;
	g_autoptr(GVariant) ghost = NULL;
	g_autoptr(GVariant) loose = NULL;
	g_autoptr(GVariant) entries = NULL;
	g_autofree gchar *lot = NULL;
	g_autofree gchar *other = NULL;
	GVariant *states[2];
	guint items;
	guint64 id;

	if (!realm_setup(&realm, NULL))
		return;
	wren = player_new(&realm, "wren", "Wren", 10.0);
	bob = player_new(&realm, "bob", "Bob", 11.0);
	carol = player_new(&realm, "carol", "Carol", 12.0);
	sword = item_state(801, LF_ITEM_GROUP_WEAPONS, 5, 120, NULL);
	dagger = item_state(802, LF_ITEM_GROUP_WEAPONS, 0, 10, NULL);
	states[0] = sword;
	states[1] = dagger;
	import_character(wren, 500, states, 2);
	import_character(bob, 900, NULL, 0);
	g_assert_cmpuint(realm_gold(&realm, "wren", &items), ==, 500);
	g_assert_cmpuint(items, ==, 2);

	/* gold: from the realm gold, refused when short */
	deposit_status(wren, 200, LF_MARKET_STATUS_OK);
	g_assert_cmpuint(realm_gold(&realm, "wren", NULL), ==, 300);
	g_assert_cmpint(purse(wren), ==, 200);
	deposit_status(wren, 1000, LF_MARKET_STATUS_PRICE);
	g_assert_cmpuint(realm_gold(&realm, "wren", NULL), ==, 300);
	g_assert_cmpint(purse(wren), ==, 200);
	g_assert_cmpint(answer(wren, lf_online_market_coins_request(wren->market, LF_MARKET_ACTION_WITHDRAW,
	                       50, NULL), NULL), ==, LF_MARKET_STATUS_OK);
	g_assert_cmpuint(realm_gold(&realm, "wren", NULL), ==, 350);

	/* an item it holds: listed, gone from the realm character */
	g_assert_cmpint(sell(wren, "region-17", sword, "Steel Longsword", "right-hand", 100, 400, &lot), ==,
	                LF_MARKET_STATUS_OK);
	g_assert_false(realm_holds(&realm, "wren", 801));
	g_assert_true(realm_holds(&realm, "wren", 802));
	/* listed once: the second claim finds nothing */
	g_assert_cmpint(sell(wren, "region-17", sword, "Steel Longsword", "right-hand", 100, 400, &other), !=,
	                LF_MARKET_STATUS_OK);
	/* one it never held */
	ghost = item_state(999, LF_ITEM_GROUP_WEAPONS, 5, 120, NULL);
	g_assert_cmpint(sell(wren, "region-17", ghost, "Steel Longsword", "right-hand", 100, 400, NULL), !=,
	                LF_MARKET_STATUS_OK);

	/* the buyer's realm character receives what it collects */
	deposit_status(bob, 500, LF_MARKET_STATUS_OK);
	g_assert_cmpuint(realm_gold(&realm, "bob", NULL), ==, 400);
	g_assert_cmpint(answer(bob, lf_online_market_lot_request(bob->market, LF_MARKET_ACTION_BUYOUT,
	                       "region-17", lot), NULL), ==, LF_MARKET_STATUS_OK);
	entries = mailbox(bob);
	g_assert_true(find_entry(entries, LF_MARKET_DELIVERY_WON, &id, NULL));
	g_assert_false(realm_holds(&realm, "bob", 801));
	g_assert_cmpint(answer(bob, lf_online_market_collect(bob->market, id, NULL), NULL), ==,
	                LF_MARKET_STATUS_OK);
	g_assert_true(realm_holds(&realm, "bob", 801));

	/* never imported: U18.1's rules, the game's pack and gold */
	deposit_status(carol, 100, LF_MARKET_STATUS_OK);
	g_assert_cmpint(purse(carol), ==, 100);
	loose = item_state(77, LF_ITEM_GROUP_WEAPONS, 1, 20, NULL);
	g_assert_cmpint(sell(carol, "region-17", loose, "Mace", "right-hand", 10, 0, NULL), ==,
	                LF_MARKET_STATUS_OK);
	realm_teardown(&realm);
}

/* ------------------------------------------------------------------ */
/* Crafts                                                             */

static LfMarketStatus
craft(
	Player         *player,
	LfCraftAction   action,
	GVariant       *args,
	GVariant      **body
){
	g_autoptr(GVariant) ignored = NULL;

	return answer(player, lf_online_crafting_request(player->crafting, action, args),
	              body != NULL ? body : &ignored);
}

static GVariant *
move(
	const gchar *material,
	gint64       count,
	const gchar *intent
){
	GVariantDict args;

	g_variant_dict_init(&args, NULL);
	g_variant_dict_insert(&args, "material", "s", material);
	g_variant_dict_insert(&args, "tier", "s", "common");
	g_variant_dict_insert(&args, "count", "x", count);
	g_variant_dict_insert(&args, "intent", "s", intent);
	return g_variant_dict_end(&args);
}

/* an import request carrying a professions state */
static GVariant *
import_args(GVariant *state)
{
	GVariantDict args;

	g_variant_dict_init(&args, NULL);
	g_variant_dict_insert_value(&args, "professions", state);
	return g_variant_dict_end(&args);
}

/* the game's professions: a miner with a bag of ore and coal */
static LfProfessions *
game_professions(void)
{
	g_autoptr(GError) error = NULL;
	LfProfessions *professions;

	professions = lf_professions_new(NULL);
	g_assert_true(lf_professions_learn(professions, "mining", &error));
	g_assert_no_error(error);
	g_assert_true(lf_professions_set_skill(professions, "mining", 20));
	lf_materials_bag_add(lf_professions_get_bag(professions), "iron-ore", LF_ITEM_TIER_COMMON, 12);
	lf_materials_bag_add(lf_professions_get_bag(professions), "coal", LF_ITEM_TIER_COMMON, 3);
	return professions;
}

/* a lie: one field of a saved state replaced (@path "state" keeps the
 * libregnum state, the rest is the professions' dictionary) */
static GVariant *
with_field(
	GVariant    *state,
	const gchar *key,
	GVariant    *value
){
	GVariantDict dict;

	g_variant_dict_init(&dict, state);
	g_variant_dict_insert_value(&dict, key, value);
	return g_variant_dict_end(&dict);
}

static void
test_crafts_import(void)
{
	Realm realm;
	Player *wren;
	Player *guest;
	g_autoptr(LfProfessions) professions = NULL;
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GVariant) body = NULL;
	g_autoptr(GVariant) lie = NULL;
	LfProfessions *realm_professions;
	LfServerWorld *world;

	if (!realm_setup(&realm, NULL))
		return;
	world = lf_server_get_world(realm.server);
	wren = player_new(&realm, "wren", "Wren", 10.0);
	guest = player_join(&realm, LF_ONLINE_MODE_GUEST, "", "Visitor", 11.0);
	professions = game_professions();
	state = g_variant_ref_sink(lf_professions_save_state(professions));

	/* before the import deposits are the game's word */
	g_assert_cmpint(craft(wren, LF_CRAFT_ACTION_DEPOSIT, move("iron-ore", 2, "pre-1"), NULL), ==,
	                LF_MARKET_STATUS_OK);

	/* lies refuse the whole import, nothing changes */
	{
		g_autoptr(LfMaterialsBag) bag = lf_materials_bag_new();

		lf_materials_bag_add(bag, "mithril-dust", LF_ITEM_TIER_COMMON, 1);
		lie = g_variant_ref_sink(with_field(state, "bag", lf_materials_bag_save_state(bag)));
	}
	g_assert_cmpint(craft(wren, LF_CRAFT_ACTION_IMPORT, import_args(lie), NULL), ==,
	                LF_MARKET_STATUS_INVALID);
	g_clear_pointer(&lie, g_variant_unref);
	lie = g_variant_ref_sink(with_field(state, "specialisations",
	                                    g_variant_new_parsed("@a{ss} {'mining': 'no-such-path'}")));
	g_assert_cmpint(craft(wren, LF_CRAFT_ACTION_IMPORT, import_args(lie), NULL), ==,
	                LF_MARKET_STATUS_INVALID);
	g_assert_cmpint(craft(wren, LF_CRAFT_ACTION_IMPORT, NULL, NULL), ==, LF_MARKET_STATUS_INVALID);
	g_assert_false(lf_server_world_crafts_imported(world, "wren"));

	/* guests have no realm professions at all */
	g_assert_cmpint(answer(guest, lf_online_crafting_import(guest->crafting, professions), &body), ==,
	                LF_MARKET_STATUS_CLOSED);
	g_clear_pointer(&body, g_variant_unref);

	/* the import, once */
	g_assert_cmpint(answer(wren, lf_online_crafting_import(wren->crafting, professions), &body), ==,
	                LF_MARKET_STATUS_OK);
	g_assert_true(lf_server_world_crafts_imported(world, "wren"));
	realm_professions = lf_server_crafting_get_professions(lf_server_get_crafting(realm.server), "wren", NULL);
	g_assert_true(lf_professions_knows(realm_professions, "mining"));
	g_assert_cmpuint(lf_professions_get_skill(realm_professions, "mining"), ==, 20);
	g_assert_cmpint(lf_server_world_get_materials(world, "wren", "m-iron-ore-2"), ==, 12);
	g_assert_cmpint(lf_server_world_get_materials(world, "wren", "m-coal-2"), ==, 3);
	g_assert_cmpint(answer(wren, lf_online_crafting_import(wren->crafting, professions), NULL), ==,
	                LF_MARKET_STATUS_DENIED);

	/* now deposits come out of the realm character's materials */
	g_assert_cmpint(craft(wren, LF_CRAFT_ACTION_DEPOSIT, move("iron-ore", 5, "dep-1"), NULL), ==,
	                LF_MARKET_STATUS_OK);
	g_assert_cmpint(lf_server_world_get_materials(world, "wren", "m-iron-ore-2"), ==, 7);
	g_assert_cmpint(lf_server_crafting_get_materials(lf_server_get_crafting(realm.server), "wren", "iron-ore",
	                                                 LF_ITEM_TIER_COMMON), ==, 7);
	g_assert_cmpint(craft(wren, LF_CRAFT_ACTION_DEPOSIT, move("coal", 4, "dep-2"), NULL), ==,
	                LF_MARKET_STATUS_ITEM);
	g_assert_cmpint(lf_server_world_get_materials(world, "wren", "m-coal-2"), ==, 3);
	/* withdrawals give them back to the realm character */
	g_assert_cmpint(craft(wren, LF_CRAFT_ACTION_WITHDRAW, move("iron-ore", 6, "wd-1"), NULL), ==,
	                LF_MARKET_STATUS_OK);
	g_assert_cmpint(lf_server_world_get_materials(world, "wren", "m-iron-ore-2"), ==, 13);
	realm_teardown(&realm);
}

/* an account whose realm professions were begun online cannot import
 * over them */
static void
test_crafts_import_refusals(void)
{
	Realm realm;
	Player *wren;
	g_autoptr(LfProfessions) professions = NULL;
	g_autoptr(GVariant) learn = NULL;
	GVariantDict args;

	if (!realm_setup(&realm, NULL))
		return;
	wren = player_new(&realm, "wren", "Wren", 10.0);
	g_variant_dict_init(&args, NULL);
	g_variant_dict_insert(&args, "profession", "s", "mining");
	g_assert_cmpint(craft(wren, LF_CRAFT_ACTION_LEARN, g_variant_dict_end(&args), NULL), ==,
	                LF_MARKET_STATUS_OK);
	professions = game_professions();
	g_assert_cmpint(answer(wren, lf_online_crafting_import(wren->crafting, professions), NULL), ==,
	                LF_MARKET_STATUS_DENIED);
	g_assert_false(lf_server_world_crafts_imported(lf_server_get_world(realm.server), "wren"));
	realm_teardown(&realm);
}

/*
 * The gaps unit: the crafts import is one store transaction (the crafter
 * and the realm character), exactly once.  A companion record the store
 * refuses (here a section the crafter kind does not have) fails the whole
 * import: the character keeps its materials, unmarked, and nothing of it
 * was written; a stopped and started realm reads the same.  The real
 * import then writes both, and both are read back after a restart.
 */
static void
test_crafts_import_atomic(void)
{
	Realm realm;
	Player *wren;
	g_autoptr(LfProfessions) professions = NULL;
	g_autoptr(GVariant) materials = NULL;
	g_autoptr(GVariant) stored = NULL;
	g_autoptr(GError) error = NULL;
	LfServerWorld *world;
	LfProfessions *realm_professions;

	if (!realm_setup(&realm, NULL))
		return;
	world = lf_server_get_world(realm.server);
	wren = player_new(&realm, "wren", "Wren", 10.0);
	materials = g_variant_ref_sink(g_variant_new_parsed("@a{sx} {'m-iron-ore-2': 12}"));

	/* --- a refused companion record: nothing happens --- */
	g_assert_false(lf_server_world_import_crafts_with(world, "wren", materials, LF_SERVER_RECORD_CRAFTER, "wren",
	                                                  g_variant_new_parsed("@a{sv} {'no-such-section': <1>}"),
	                                                  &error));
	g_assert_nonnull(error);
	g_clear_error(&error);
	g_assert_false(lf_server_world_crafts_imported(world, "wren"));
	g_assert_cmpint(lf_server_world_get_materials(world, "wren", "m-iron-ore-2"), ==, 0);
	stored = lf_server_store_load_record(lf_server_get_store(realm.server), LF_SERVER_RECORD_CHARACTER, "wren",
	                                     &error);
	if (stored != NULL) {
		g_autoptr(GVariant) character = NULL;
		gboolean done;

		character = g_variant_lookup_value(stored, "character", G_VARIANT_TYPE_VARDICT);
		done = FALSE;
		if (character != NULL)
			(void)g_variant_lookup(character, "crafts-imported", "b", &done);
		g_assert_false(done);
	}
	g_clear_error(&error);

	/* --- the import itself: both records, once --- */
	professions = game_professions();
	g_assert_cmpint(answer(wren, lf_online_crafting_import(wren->crafting, professions), NULL), ==,
	                LF_MARKET_STATUS_OK);
	g_assert_true(lf_server_world_crafts_imported(world, "wren"));
	g_assert_cmpint(lf_server_world_get_materials(world, "wren", "m-iron-ore-2"), ==, 12);

	/* --- a restart reads both back --- */
	g_ptr_array_set_size(realm.players, 0);
	stop_server(&realm);
	start_server(&realm);
	wren = player_join(&realm, LF_ONLINE_MODE_LOGIN, "wren", "Wren", 10.0);
	world = lf_server_get_world(realm.server);
	g_assert_true(lf_server_world_crafts_imported(world, "wren"));
	g_assert_cmpint(lf_server_world_get_materials(world, "wren", "m-iron-ore-2"), ==, 12);
	realm_professions = lf_server_crafting_get_professions(lf_server_get_crafting(realm.server), "wren", NULL);
	g_assert_nonnull(realm_professions);
	g_assert_true(lf_professions_knows(realm_professions, "mining"));
	/* and an import again is refused, nothing doubled */
	g_assert_cmpint(answer(wren, lf_online_crafting_import(wren->crafting, professions), NULL), ==,
	                LF_MARKET_STATUS_DENIED);
	g_assert_cmpint(lf_server_world_get_materials(world, "wren", "m-iron-ore-2"), ==, 12);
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
	g_test_add_func("/online/character-authority/items-and-gold", test_items_and_gold);
	g_test_add_func("/online/character-authority/crafts-import", test_crafts_import);
	g_test_add_func("/online/character-authority/crafts-import-refusals", test_crafts_import_refusals);
	g_test_add_func("/online/character-authority/crafts-import-atomic", test_crafts_import_atomic);
	return g_test_run();
}
