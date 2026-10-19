/*
 * test-online-crafting.c - online professions, the notice board and
 *                          crafting orders on a local test realm (M18,
 *                          U18.2)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hermetic, like test-online-market.c: every test generates its own
 * certificate, runs an LfServer on 127.0.0.1 with a free port and a store
 * in a temporary directory, and connects registered players through
 * LfOnlineClient, LfOnlineMarket (the purse, the mailbox) and
 * LfOnlineCrafting in the same process.  The market's clock is the
 * test's, so claims lapse and orders expire on demand.
 *
 * What is checked:
 *   - realm professions: learning, refusals, guests closed, the state;
 *   - gathering rolled by the server into the realm materials, once per
 *     intent, the cool-down, unknown nodes;
 *   - crafting from the realm materials: a material product, an item
 *     product as a ticket in the mailbox, refusals that change nothing;
 *   - material deposits and withdrawals, once per intent, the bounds;
 *   - crafting orders: posting escrows the reagents and the fee, one
 *     claim at a time, fulfilling pays the crafter less the cut and gives
 *     the requester the product (materials, or an item ticket delivered
 *     once), withdrawing, expiry, addressed orders, the limits;
 *   - two crafters claiming one order in the same pass: exactly one;
 *   - a crafter who disconnects: the claim lapses, another takes it, the
 *     first can no longer deliver;
 *   - writs: today's list, the reward once a day;
 *   - crashes: planned crafts finished at the start exactly once (ledger
 *     not yet run, ledger already run, refused meanwhile), a board entry
 *     never created dropped, an order fulfilled in the ledger but still
 *     on the board delivered once across restarts;
 *   - where (the integration): a crafting world's gather spots in reach
 *     of the authoritative position, the node kind's places, the spot's
 *     own regrowth on the realm clock, stations only in the buildings
 *     that hold them, unknown rooms unchecked, malformed rooms refused;
 *   - RESOLVE; the wire's validation of the craft opcodes; conservation.
 */

#include <librefall.h>
#include <libregnum.h>

#include <string.h>
#include <glib/gstdio.h>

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
	Realm            *realm;
	gchar            *account;
	LfOnlineClient   *client;
	LfOnlineMarket   *market;
	LfOnlineCrafting *crafting;
	GHashTable       *replies;   /* request id -> GVariant "(uu@a{sv})" (craft and market) */
	GPtrArray        *notices;   /* bodies of pushed craft notices */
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
	g_clear_object(&player->crafting);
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

static gboolean
realm_setup(
	Realm              *realm,
	const gchar *const *settings
){
	g_autoptr(GError) error = NULL;
	guint i;

	memset(realm, 0, sizeof(*realm));
	/* in the past: the start's reconciliation runs before the test clock
	 * is set (on the real clock), so claims taken here have lapsed by then */
	realm->now = 1700000000;
	realm->dir = g_dir_make_tmp("lf-crafting-XXXXXX", &error);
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
	             "tls-certificate", realm->cert, "tls-key", realm->key, "realm-name", "Crafting Realm",
	             "auth-burst", 100u, "auth-rate", 100.0, "market-burst", 1000u, "market-rate", 1000.0,
	             "crafting-burst", 1000u, "crafting-rate", 1000.0, NULL);
	for (i = 0; settings != NULL && settings[i] != NULL; i += 2) {
		lf_server_config_set_from_string(realm->config, settings[i], settings[i + 1], &error);
		g_assert_no_error(error);
	}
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
on_market_reply(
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
	if (request == 0)
		return;
	g_hash_table_replace(player->replies, g_memdup2(&request, sizeof(request)),
	                     g_variant_ref_sink(g_variant_new("(uu@a{sv})", (guint32)action, (guint32)status, body)));
}

static void
on_craft_reply(
	LfOnlineCrafting *crafting,
	guint64           request,
	gint              action,
	gint              status,
	GVariant         *body,
	gpointer          user_data
){
	Player *player;

	(void)crafting;
	player = (Player *)user_data;
	if (request == 0) {
		g_ptr_array_add(player->notices, g_variant_ref(body));
		return;
	}
	g_hash_table_replace(player->replies, g_memdup2(&request, sizeof(request)),
	                     g_variant_ref_sink(g_variant_new("(uu@a{sv})", (guint32)action, (guint32)status, body)));
}

static gboolean
is_settled(gpointer data)
{
	LfOnlineState state;

	state = lf_online_client_get_state(LF_ONLINE_CLIENT(data));
	return state == LF_ONLINE_STATE_ONLINE || state == LF_ONLINE_STATE_REFUSED ||
	       state == LF_ONLINE_STATE_FAILED;
}

static Player *
player_join(
	Realm        *realm,
	LfOnlineMode  mode,
	const gchar  *account
){
	g_autoptr(GError) error = NULL;
	Player *player;

	player = g_new0(Player, 1);
	player->realm = realm;
	player->replies = g_hash_table_new_full(g_int64_hash, g_int64_equal, g_free, (GDestroyNotify)g_variant_unref);
	player->notices = g_ptr_array_new_with_free_func((GDestroyNotify)g_variant_unref);
	player->client = lf_online_client_new();
	g_assert_true(lf_online_client_set_trust_file(player->client, realm->cert, &error));
	g_assert_no_error(error);
	player->market = lf_online_market_new(player->client);
	player->crafting = lf_online_crafting_new(player->client, NULL);
	g_signal_connect(player->market, "reply", G_CALLBACK(on_market_reply), player);
	g_signal_connect(player->crafting, "reply", G_CALLBACK(on_craft_reply), player);
	g_ptr_array_add(realm->players, player);
	g_assert_true(lf_online_client_connect(player->client, "localhost", lf_server_get_port(realm->server), mode,
	                                       account, mode == LF_ONLINE_MODE_GUEST ? "" : PASSWORD, account, NULL));
	g_assert_true(run_until(realm, is_settled, player->client, 30.0));
	g_assert_cmpint(lf_online_client_get_state(player->client), ==, LF_ONLINE_STATE_ONLINE);
	player->account = g_strdup(lf_online_client_get_account(player->client));
	g_assert_true(lf_online_client_enter(player->client, ROOM, 0.0, 0.0, 10.0, 0.0));
	return player;
}

static Player *
player_new(
	Realm       *realm,
	const gchar *account
){
	return player_join(realm, LF_ONLINE_MODE_REGISTER, account);
}

/* a registered player logging in again (after a restart, a disconnect) */
static Player *
player_again(
	Realm       *realm,
	const gchar *account
){
	return player_join(realm, LF_ONLINE_MODE_LOGIN, account);
}

typedef struct {
	Player  *player;
	guint64  request;
} Waiting;

static gboolean
replied(gpointer data)
{
	Waiting *waiting;

	waiting = (Waiting *)data;
	return g_hash_table_contains(waiting->player->replies, &waiting->request);
}

/* the reply to @request: its status, the body in @body (optional) */
static LfMarketStatus
answer(
	Player    *player,
	guint64    request,
	GVariant **body
){
	Waiting waiting;
	GVariant *reply;
	GVariant *found;
	guint32 action;
	guint32 status;

	g_assert_cmpuint(request, !=, 0);
	waiting.player = player;
	waiting.request = request;
	g_assert_true(run_until(player->realm, replied, &waiting, 10.0));
	reply = (GVariant *)g_hash_table_lookup(player->replies, &request);
	g_variant_get(reply, "(uu@a{sv})", &action, &status, &found);
	if (body != NULL)
		*body = found;
	else
		g_variant_unref(found);
	return (LfMarketStatus)status;
}

/* one craft request with one string argument */
static LfMarketStatus
craft_ask(
	Player         *player,
	LfCraftAction   action,
	const gchar    *key,
	const gchar    *value,
	GVariant      **body
){
	return answer(player, lf_online_crafting_simple(player->crafting, action, key, value, LF_TIMING_GRADE_GOOD),
	              body);
}

/* a request with arguments (floating) */
static LfMarketStatus
craft_args(
	Player         *player,
	LfCraftAction   action,
	GVariant       *args,
	GVariant      **body
){
	return answer(player, lf_online_crafting_request(player->crafting, action, args), body);
}

static gint64
purse(Player *player)
{
	g_autoptr(GVariant) body = NULL;
	gint64 coins;

	g_assert_cmpint(answer(player, lf_online_market_request(player->market, LF_MARKET_ACTION_PURSE, NULL), &body),
	                ==, LF_MARKET_STATUS_OK);
	g_assert_true(g_variant_lookup(body, "coins", "x", &coins));
	return coins;
}

static void
deposit_gold(
	Player *player,
	gint64  coins
){
	g_assert_cmpint(answer(player, lf_online_market_coins_request(player->market, LF_MARKET_ACTION_DEPOSIT,
	                                                                coins, NULL), NULL), ==, LF_MARKET_STATUS_OK);
}

static LfServerCrafting *
crafting_of(Realm *realm)
{
	return lf_server_get_crafting(realm->server);
}

static gint64
held(
	Realm       *realm,
	const gchar *account,
	const gchar *material,
	LfItemTier   tier
){
	return lf_server_crafting_get_materials(crafting_of(realm), account, material, tier);
}

static void
grant(
	Realm       *realm,
	const gchar *account,
	const gchar *material,
	gint64       count
){
	g_autoptr(GError) error = NULL;
	g_autofree gchar *op = NULL;
	static guint serial;

	op = g_strdup_printf("test-grant-%u", ++serial);
	g_assert_true(lf_server_crafting_grant_materials(crafting_of(realm), account, material, LF_ITEM_TIER_COMMON,
	                                                 count, op, &error));
	g_assert_no_error(error);
}

static void
learn(
	Player      *player,
	const gchar *profession
){
	g_assert_cmpint(craft_ask(player, LF_CRAFT_ACTION_LEARN, "profession", profession, NULL), ==,
	                LF_MARKET_STATUS_OK);
}

/* the mailbox entries of a kind */
static guint
mailbox_count(
	Player               *player,
	LfMarketDeliveryKind  kind,
	guint64              *first_entry
){
	g_autoptr(GVariant) body = NULL;
	g_autoptr(GVariant) entries = NULL;
	GVariantIter iter;
	GVariant *entry;
	guint count;

	g_assert_cmpint(answer(player, lf_online_market_request(player->market, LF_MARKET_ACTION_MAILBOX, NULL), &body),
	                ==, LF_MARKET_STATUS_OK);
	entries = g_variant_lookup_value(body, "entries", G_VARIANT_TYPE("aa{sv}"));
	g_assert_nonnull(entries);
	count = 0;
	if (first_entry != NULL)
		*first_entry = 0;
	g_variant_iter_init(&iter, entries);
	while ((entry = g_variant_iter_next_value(&iter)) != NULL) {
		guint32 found;

		if (g_variant_lookup(entry, "kind", "u", &found) && found == (guint32)kind) {
			if (count == 0 && first_entry != NULL)
				g_assert_true(g_variant_lookup(entry, "id", "t", first_entry));
			count++;
		}
		g_variant_unref(entry);
	}
	return count;
}

/* collects a mailbox entry: the item record the game receives */
static GVariant *
collect(
	Player  *player,
	guint64  entry
){
	g_autoptr(GVariant) body = NULL;
	g_autoptr(GVariant) taken = NULL;
	g_autofree gchar *intent = lf_online_market_new_intent();

	g_assert_cmpint(answer(player, lf_online_market_collect(player->market, entry, intent), &body), ==,
	                LF_MARKET_STATUS_OK);
	taken = g_variant_lookup_value(body, "entry", G_VARIANT_TYPE_VARDICT);
	g_assert_nonnull(taken);
	return g_variant_lookup_value(taken, "item", G_VARIANT_TYPE_VARDICT);
}

/* posts an order for @recipe; returns its id (owned) */
static gchar *
post(
	Player      *player,
	const gchar *recipe,
	gint64       fee,
	guint        hours,
	const gchar *crafter
){
	g_autoptr(GVariant) body = NULL;
	const gchar *order;

	g_assert_cmpint(answer(player, lf_online_crafting_post(player->crafting, recipe, fee, hours, crafter, "please"),
	                       &body), ==, LF_MARKET_STATUS_OK);
	g_assert_true(g_variant_lookup(body, "order", "&s", &order));
	return g_strdup(order);
}

static GVariant *
fulfil_args(
	const gchar *order,
	const gchar *intent
){
	GVariantDict args;

	g_variant_dict_init(&args, NULL);
	g_variant_dict_insert(&args, "order", "s", order);
	g_variant_dict_insert(&args, "grade", "u", (guint32)LF_TIMING_GRADE_GOOD);
	g_variant_dict_insert(&args, "intent", "s", intent);
	return g_variant_dict_end(&args);
}

static GVariant *
move_args(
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

/* a blacksmith with the skill for daggers */
static Player *
blacksmith(
	Realm       *realm,
	const gchar *account
){
	Player *player;
	LfProfessions *professions;

	player = player_new(realm, account);
	learn(player, "blacksmithing");
	professions = lf_server_crafting_get_professions(crafting_of(realm), player->account, NULL);
	g_assert_nonnull(professions);
	g_assert_true(lf_professions_set_skill(professions, "blacksmithing", 20));
	return player;
}

/* ------------------------------------------------------------------ */
/* Professions                                                        */

static void
test_professions(void)
{
	Realm realm;
	g_autoptr(GVariant) body = NULL;
	g_autoptr(GVariant) known = NULL;
	g_autoptr(GVariant) recipes = NULL;
	Player *wren;
	Player *guest;

	if (!realm_setup(&realm, NULL))
		return;
	wren = player_new(&realm, "wren");
	g_assert_cmpint(craft_ask(wren, LF_CRAFT_ACTION_STATE, NULL, NULL, &body), ==, LF_MARKET_STATUS_OK);
	known = g_variant_lookup_value(body, "known", G_VARIANT_TYPE("aa{sv}"));
	g_assert_cmpuint(g_variant_n_children(known), ==, 0);
	g_clear_pointer(&body, g_variant_unref);
	g_clear_pointer(&known, g_variant_unref);

	learn(wren, "mining");
	g_assert_cmpint(craft_ask(wren, LF_CRAFT_ACTION_LEARN, "profession", "blacksmithing", &body), ==,
	                LF_MARKET_STATUS_OK);
	known = g_variant_lookup_value(body, "known", G_VARIANT_TYPE("aa{sv}"));
	recipes = g_variant_lookup_value(body, "recipes", G_VARIANT_TYPE_STRING_ARRAY);
	g_assert_cmpuint(g_variant_n_children(known), ==, 2);
	g_assert_cmpuint(g_variant_n_children(recipes), >, 0);
	g_clear_pointer(&body, g_variant_unref);
	/* refusals */
	g_assert_cmpint(craft_ask(wren, LF_CRAFT_ACTION_LEARN, "profession", "necromancy", NULL), ==,
	                LF_MARKET_STATUS_DENIED);
	g_assert_cmpint(craft_ask(wren, LF_CRAFT_ACTION_UNLEARN, "profession", "fishing", NULL), ==,
	                LF_MARKET_STATUS_DENIED);
	g_assert_cmpint(craft_ask(wren, LF_CRAFT_ACTION_SPECIALISE, "profession", "blacksmithing", NULL), ==,
	                LF_MARKET_STATUS_DENIED);
	g_assert_cmpint(craft_args(wren, LF_CRAFT_ACTION_LEARN, NULL, NULL), ==, LF_MARKET_STATUS_INVALID);
	/* training costs purse gold: an empty purse refuses, a full one pays */
	{
		LfProfessions *realm_professions;
		guint cap;

		realm_professions = lf_server_crafting_get_professions(crafting_of(&realm), "wren", NULL);
		cap = lf_professions_get_max_skill(realm_professions, "mining");
		/* the next rank needs the skill near the cap */
		g_assert_true(lf_professions_set_skill(realm_professions, "mining", cap));
		g_assert_cmpint(craft_ask(wren, LF_CRAFT_ACTION_TRAIN, "profession", "mining", NULL), ==,
		                LF_MARKET_STATUS_INSUFFICIENT);
		g_assert_cmpuint(lf_professions_get_max_skill(realm_professions, "mining"), ==, cap);
		deposit_gold(wren, 1000);
		g_assert_cmpint(craft_ask(wren, LF_CRAFT_ACTION_TRAIN, "profession", "mining", NULL), ==,
		                LF_MARKET_STATUS_OK);
		g_assert_cmpuint(lf_professions_get_max_skill(realm_professions, "mining"), >, cap);
	}
	g_assert_cmpint(purse(wren), <, 1000);
	/* the trainer's recipe, paid */
	{
		gint64 before = purse(wren);

		lf_professions_set_skill(lf_server_crafting_get_professions(crafting_of(&realm), "wren", NULL),
		                         "blacksmithing", 30);
		g_assert_cmpint(craft_ask(wren, LF_CRAFT_ACTION_LEARN_RECIPE, "recipe", "smelt-steel", NULL), ==,
		                LF_MARKET_STATUS_OK);
		g_assert_cmpint(purse(wren), ==, before - 80);
	}

	/* guests have no realm professions */
	guest = player_join(&realm, LF_ONLINE_MODE_GUEST, NULL);
	g_assert_cmpint(craft_ask(guest, LF_CRAFT_ACTION_STATE, NULL, NULL, NULL), ==, LF_MARKET_STATUS_CLOSED);
	realm_teardown(&realm);
}

static void
test_closed(void)
{
	static const gchar *const settings[] = { "crafting", "false", NULL };
	Realm realm;
	Player *wren;

	if (!realm_setup(&realm, settings))
		return;
	wren = player_new(&realm, "wren");
	g_assert_cmpint(craft_ask(wren, LF_CRAFT_ACTION_STATE, NULL, NULL, NULL), ==, LF_MARKET_STATUS_CLOSED);
	realm_teardown(&realm);
}

/* ------------------------------------------------------------------ */
/* Gathering                                                          */

static void
test_gather(void)
{
	Realm realm;
	g_autoptr(GVariant) first = NULL;
	g_autoptr(GVariant) again = NULL;
	Player *wren;
	gint64 ore;
	GVariantDict args;
	guint i;

	if (!realm_setup(&realm, NULL))
		return;
	wren = player_new(&realm, "wren");
	/* without mining the node refuses */
	g_assert_cmpint(craft_ask(wren, LF_CRAFT_ACTION_GATHER, "node", "iron-vein", NULL), ==, LF_MARKET_STATUS_DENIED);
	learn(wren, "mining");
	g_assert_cmpint(craft_ask(wren, LF_CRAFT_ACTION_GATHER, "node", "no-such-node", NULL), ==,
	                LF_MARKET_STATUS_INVALID);

	/* one gather with a known intent: the yield lands in the realm materials */
	g_variant_dict_init(&args, NULL);
	g_variant_dict_insert(&args, "node", "s", "iron-vein");
	g_variant_dict_insert(&args, "intent", "s", "gather-one");
	g_assert_cmpint(craft_args(wren, LF_CRAFT_ACTION_GATHER, g_variant_dict_end(&args), &first), ==,
	                LF_MARKET_STATUS_OK);
	ore = 0;
	for (i = LF_ITEM_TIER_POOR; i <= LF_ITEM_TIER_LEGENDARY; i++)
		ore += held(&realm, "wren", "iron-ore", (LfItemTier)i);
	g_assert_cmpint(ore, >=, 1);
	g_assert_cmpint(ore, <=, 4);
	/* the same intent again: the same answer, nothing more */
	g_variant_dict_init(&args, NULL);
	g_variant_dict_insert(&args, "node", "s", "iron-vein");
	g_variant_dict_insert(&args, "intent", "s", "gather-one");
	g_assert_cmpint(craft_args(wren, LF_CRAFT_ACTION_GATHER, g_variant_dict_end(&args), &again), ==,
	                LF_MARKET_STATUS_OK);
	g_assert_true(g_variant_equal(first, again));
	{
		gint64 now_ore = 0;

		for (i = LF_ITEM_TIER_POOR; i <= LF_ITEM_TIER_LEGENDARY; i++)
			now_ore += held(&realm, "wren", "iron-ore", (LfItemTier)i);
		g_assert_cmpint(now_ore, ==, ore);
	}
	/* a new gather of the same kind waits for the cool-down */
	g_assert_cmpint(craft_ask(wren, LF_CRAFT_ACTION_GATHER, "node", "iron-vein", NULL), ==,
	                LF_MARKET_STATUS_RATE_LIMITED);
	realm.now += 6;
	g_assert_cmpint(craft_ask(wren, LF_CRAFT_ACTION_GATHER, "node", "iron-vein", NULL), ==, LF_MARKET_STATUS_OK);
	/* the skill rises with gathering, and lives on the server */
	for (i = 0; i < 40; i++) {
		realm.now += 6;
		g_assert_cmpint(craft_ask(wren, LF_CRAFT_ACTION_GATHER, "node", "iron-vein", NULL), ==, LF_MARKET_STATUS_OK);
	}
	g_assert_cmpuint(lf_professions_get_skill(lf_server_crafting_get_professions(crafting_of(&realm), "wren", NULL),
	                                          "mining"), >, 1);
	realm_teardown(&realm);
}

/* ------------------------------------------------------------------ */
/* Crafting and materials                                             */

static void
test_craft(void)
{
	Realm realm;
	g_autoptr(GVariant) body = NULL;
	g_autoptr(GVariant) ticket = NULL;
	g_autoptr(GVariant) state = NULL;
	Player *wren;
	gboolean item;
	const gchar *recipe;
	LfItemTier tier;
	gint count;
	guint64 seed;
	GVariantDict args;

	if (!realm_setup(&realm, NULL))
		return;
	wren = blacksmith(&realm, "wren");
	/* not enough materials: refused, nothing taken, no skill gained */
	grant(&realm, "wren", "iron-ore", 1);
	g_assert_cmpint(craft_ask(wren, LF_CRAFT_ACTION_CRAFT, "recipe", "smelt-iron", NULL), ==, LF_MARKET_STATUS_DENIED);
	g_assert_cmpint(held(&realm, "wren", "iron-ore", LF_ITEM_TIER_COMMON), ==, 1);
	g_assert_cmpint(craft_ask(wren, LF_CRAFT_ACTION_CRAFT, "recipe", "iron-longsword", NULL), ==,
	                LF_MARKET_STATUS_DENIED);

	/* a material product: the reagents go, the ingot comes, once per intent */
	grant(&realm, "wren", "iron-ore", 3);
	grant(&realm, "wren", "coal", 2);
	g_variant_dict_init(&args, NULL);
	g_variant_dict_insert(&args, "recipe", "s", "smelt-iron");
	g_variant_dict_insert(&args, "intent", "s", "smelt-1");
	g_assert_cmpint(craft_args(wren, LF_CRAFT_ACTION_CRAFT, g_variant_dict_end(&args), &body), ==,
	                LF_MARKET_STATUS_OK);
	g_assert_true(g_variant_lookup(body, "item", "b", &item));
	g_assert_false(item);
	g_assert_cmpint(held(&realm, "wren", "iron-ore", LF_ITEM_TIER_COMMON), ==, 2);
	g_assert_cmpint(held(&realm, "wren", "coal", LF_ITEM_TIER_COMMON), ==, 1);
	{
		gint64 ingots = 0;
		gint t;

		for (t = LF_ITEM_TIER_POOR; t <= LF_ITEM_TIER_LEGENDARY; t++)
			ingots += held(&realm, "wren", "iron-ingot", (LfItemTier)t);
		g_assert_cmpint(ingots, >=, 1);
		g_assert_cmpint(ingots, <=, 2);
	}
	g_clear_pointer(&body, g_variant_unref);
	g_variant_dict_init(&args, NULL);
	g_variant_dict_insert(&args, "recipe", "s", "smelt-iron");
	g_variant_dict_insert(&args, "intent", "s", "smelt-1");
	g_assert_cmpint(craft_args(wren, LF_CRAFT_ACTION_CRAFT, g_variant_dict_end(&args), NULL), ==,
	                LF_MARKET_STATUS_OK);
	g_assert_cmpint(held(&realm, "wren", "iron-ore", LF_ITEM_TIER_COMMON), ==, 2);

	/* an item product: a ticket waits in the mailbox */
	grant(&realm, "wren", "iron-ingot", 2);
	g_assert_cmpint(craft_ask(wren, LF_CRAFT_ACTION_CRAFT, "recipe", "iron-dagger", &body), ==, LF_MARKET_STATUS_OK);
	g_assert_true(g_variant_lookup(body, "item", "b", &item));
	g_assert_true(item);
	{
		guint64 entry;

		g_assert_cmpuint(mailbox_count(wren, LF_MARKET_DELIVERY_CRAFTED, &entry), ==, 1);
		ticket = collect(wren, entry);
		g_assert_nonnull(ticket);
		g_assert_cmpuint(mailbox_count(wren, LF_MARKET_DELIVERY_CRAFTED, NULL), ==, 0);
	}
	state = g_variant_lookup_value(ticket, "state", G_VARIANT_TYPE_VARDICT);
	g_assert_true(lf_craft_ticket_parse(state, &recipe, &tier, &count, &seed));
	g_assert_cmpstr(recipe, ==, "iron-dagger");
	g_assert_cmpint(count, >=, 1);
	g_assert_cmpint(tier, >=, LF_ITEM_TIER_POOR);
	/* a ticket is no item state the market would take */
	g_assert_false(lf_server_item_rules_check_state(state, NULL));
	realm_teardown(&realm);
}

static void
test_materials(void)
{
	static const gchar *const settings[] = { "crafting-max-materials", "50", NULL };
	Realm realm;
	g_autoptr(GVariant) body = NULL;
	Player *wren;

	if (!realm_setup(&realm, settings))
		return;
	wren = player_new(&realm, "wren");
	g_assert_cmpint(craft_args(wren, LF_CRAFT_ACTION_DEPOSIT, move_args("iron-ore", 10, "dep-a"), NULL), ==,
	                LF_MARKET_STATUS_OK);
	g_assert_cmpint(craft_args(wren, LF_CRAFT_ACTION_DEPOSIT, move_args("iron-ore", 10, "dep-a"), NULL), ==,
	                LF_MARKET_STATUS_OK);
	g_assert_cmpint(held(&realm, "wren", "iron-ore", LF_ITEM_TIER_COMMON), ==, 10);
	/* bounds: unknown material, too many at once, no intent */
	g_assert_cmpint(craft_args(wren, LF_CRAFT_ACTION_DEPOSIT, move_args("mithril-dust", 1, "dep-b"), NULL), ==,
	                LF_MARKET_STATUS_INVALID);
	g_assert_cmpint(craft_args(wren, LF_CRAFT_ACTION_DEPOSIT, move_args("iron-ore", 51, "dep-c"), NULL), ==,
	                LF_MARKET_STATUS_INVALID);
	g_assert_cmpint(craft_args(wren, LF_CRAFT_ACTION_DEPOSIT, move_args("iron-ore", 1, "bad intent!"), NULL), ==,
	                LF_MARKET_STATUS_INVALID);
	/* withdrawals: never more than held, once per intent */
	g_assert_cmpint(craft_args(wren, LF_CRAFT_ACTION_WITHDRAW, move_args("iron-ore", 11, "wd-a"), NULL), ==,
	                LF_MARKET_STATUS_INSUFFICIENT);
	g_assert_cmpint(craft_args(wren, LF_CRAFT_ACTION_WITHDRAW, move_args("iron-ore", 4, "wd-b"), &body), ==,
	                LF_MARKET_STATUS_OK);
	g_assert_cmpint(craft_args(wren, LF_CRAFT_ACTION_WITHDRAW, move_args("iron-ore", 4, "wd-b"), NULL), ==,
	                LF_MARKET_STATUS_OK);
	g_assert_cmpint(held(&realm, "wren", "iron-ore", LF_ITEM_TIER_COMMON), ==, 6);

	/* resolve: applied and never-sent intents told apart */
	{
		g_autoptr(GVariant) resolved = NULL;
		g_autoptr(GVariant) answer_body = NULL;
		GVariantBuilder pending;
		GVariantDict args;
		GVariantIter iter;
		GVariant *entry;
		guint applied;

		g_variant_builder_init(&pending, G_VARIANT_TYPE("a(us)"));
		g_variant_builder_add(&pending, "(us)", (guint32)LF_CRAFT_ACTION_DEPOSIT, "dep-a");
		g_variant_builder_add(&pending, "(us)", (guint32)LF_CRAFT_ACTION_DEPOSIT, "never-sent");
		g_variant_builder_add(&pending, "(us)", (guint32)LF_CRAFT_ACTION_WITHDRAW, "wd-b");
		g_variant_builder_add(&pending, "(us)", (guint32)LF_CRAFT_ACTION_WITHDRAW, "wd-a");
		g_variant_dict_init(&args, NULL);
		g_variant_dict_insert_value(&args, "pending", g_variant_builder_end(&pending));
		g_assert_cmpint(craft_args(wren, LF_CRAFT_ACTION_RESOLVE, g_variant_dict_end(&args), &answer_body), ==,
		                LF_MARKET_STATUS_OK);
		resolved = g_variant_lookup_value(answer_body, "resolved", G_VARIANT_TYPE("aa{sv}"));
		g_assert_cmpuint(g_variant_n_children(resolved), ==, 4);
		applied = 0;
		g_variant_iter_init(&iter, resolved);
		while ((entry = g_variant_iter_next_value(&iter)) != NULL) {
			const gchar *intent;
			gboolean done;

			g_assert_true(g_variant_lookup(entry, "intent", "&s", &intent));
			g_assert_true(g_variant_lookup(entry, "applied", "b", &done));
			g_assert_cmpint(done, ==, g_strcmp0(intent, "dep-a") == 0 || g_strcmp0(intent, "wd-b") == 0);
			applied += done ? 1 : 0;
			g_variant_unref(entry);
		}
		g_assert_cmpuint(applied, ==, 2);
	}
	realm_teardown(&realm);
}

/* ------------------------------------------------------------------ */
/* Orders                                                             */

static void
test_orders(void)
{
	Realm realm;
	g_autoptr(GVariant) body = NULL;
	g_autofree gchar *order = NULL;
	g_autofree gchar *dagger = NULL;
	g_autoptr(GVariant) ticket = NULL;
	Player *alice;
	Player *bob;
	Player *carol;
	gint64 ingots;
	gint t;

	if (!realm_setup(&realm, NULL))
		return;
	alice = player_new(&realm, "alice");
	bob = blacksmith(&realm, "bob");
	carol = blacksmith(&realm, "carol");
	deposit_gold(alice, 500);

	/* posting escrows the reagents and the fee */
	g_assert_cmpint(answer(alice, lf_online_crafting_post(alice->crafting, "smelt-iron", 100, 24, NULL, NULL), NULL),
	                ==, LF_MARKET_STATUS_INSUFFICIENT);
	g_assert_cmpint(purse(alice), ==, 500);
	grant(&realm, "alice", "iron-ore", 2);
	grant(&realm, "alice", "coal", 1);
	order = post(alice, "smelt-iron", 100, 24, NULL);
	g_assert_cmpint(purse(alice), ==, 400);
	g_assert_cmpint(held(&realm, "alice", "iron-ore", LF_ITEM_TIER_COMMON), ==, 0);
	g_assert_cmpint(held(&realm, "alice", "coal", LF_ITEM_TIER_COMMON), ==, 0);
	g_assert_cmpuint(lf_server_crafting_get_order_count(crafting_of(&realm)), ==, 1);
	g_assert_cmpint(craft_args(bob, LF_CRAFT_ACTION_BOARD, NULL, &body), ==, LF_MARKET_STATUS_OK);
	{
		g_autoptr(GVariant) orders = g_variant_lookup_value(body, "orders", G_VARIANT_TYPE("aa{sv}"));

		g_assert_cmpuint(g_variant_n_children(orders), ==, 1);
	}
	g_clear_pointer(&body, g_variant_unref);

	/* the requester cannot claim; one crafter at a time; no withdrawing while held */
	g_assert_cmpint(craft_ask(alice, LF_CRAFT_ACTION_CLAIM, "order", order, NULL), ==, LF_MARKET_STATUS_DENIED);
	g_assert_cmpint(craft_ask(bob, LF_CRAFT_ACTION_CLAIM, "order", order, NULL), ==, LF_MARKET_STATUS_OK);
	g_assert_cmpint(craft_ask(carol, LF_CRAFT_ACTION_CLAIM, "order", order, NULL), ==, LF_MARKET_STATUS_DENIED);
	g_assert_cmpint(craft_ask(alice, LF_CRAFT_ACTION_CANCEL, "order", order, NULL), ==, LF_MARKET_STATUS_DENIED);
	g_assert_cmpint(answer(carol, lf_online_crafting_request(carol->crafting, LF_CRAFT_ACTION_FULFIL,
	                                                          fulfil_args(order, "carol-ful")), NULL),
	                ==, LF_MARKET_STATUS_DENIED);

	/* fulfilling: the crafter gets the fee less the cut, the requester the ingot */
	g_assert_cmpint(answer(bob, lf_online_crafting_request(bob->crafting, LF_CRAFT_ACTION_FULFIL,
	                                                        fulfil_args(order, "bob-ful")), &body),
	                ==, LF_MARKET_STATUS_OK);
	g_clear_pointer(&body, g_variant_unref);
	g_assert_cmpint(purse(bob), ==, 95);
	g_assert_cmpint(lf_server_market_get_house_balance(lf_server_get_market(realm.server), "crafting"), >=, 0);
	ingots = 0;
	for (t = LF_ITEM_TIER_POOR; t <= LF_ITEM_TIER_LEGENDARY; t++)
		ingots += held(&realm, "alice", "iron-ingot", (LfItemTier)t);
	g_assert_cmpint(ingots, >=, 1);
	g_assert_cmpuint(lf_server_crafting_get_order_count(crafting_of(&realm)), ==, 0);
	/* the same intent again: the same answer, nothing paid twice */
	g_assert_cmpint(answer(bob, lf_online_crafting_request(bob->crafting, LF_CRAFT_ACTION_FULFIL,
	                                                        fulfil_args(order, "bob-ful")), NULL),
	                ==, LF_MARKET_STATUS_OK);
	g_assert_cmpint(purse(bob), ==, 95);
	g_assert_cmpint(answer(bob, lf_online_crafting_request(bob->crafting, LF_CRAFT_ACTION_FULFIL,
	                                                        fulfil_args(order, "bob-ful-2")), NULL),
	                ==, LF_MARKET_STATUS_NOT_FOUND);
	/* the requester heard of it */
	g_assert_cmpuint(alice->notices->len, >=, 1);

	/* an item order: the ticket reaches the requester's mailbox, once */
	grant(&realm, "alice", "iron-ingot", 2);
	{
		gint64 before;

		before = 0;
		for (t = LF_ITEM_TIER_POOR; t <= LF_ITEM_TIER_LEGENDARY; t++)
			before += held(&realm, "alice", "iron-ingot", (LfItemTier)t);
		dagger = post(alice, "iron-dagger", 0, 24, "carol");
		ingots = 0;
		for (t = LF_ITEM_TIER_POOR; t <= LF_ITEM_TIER_LEGENDARY; t++)
			ingots += held(&realm, "alice", "iron-ingot", (LfItemTier)t);
		g_assert_cmpint(ingots, ==, before - 2);
	}
	/* addressed to carol: bob may not take it */
	g_assert_cmpint(craft_ask(bob, LF_CRAFT_ACTION_CLAIM, "order", dagger, NULL), ==, LF_MARKET_STATUS_DENIED);
	g_assert_cmpint(craft_ask(carol, LF_CRAFT_ACTION_CLAIM, "order", dagger, NULL), ==, LF_MARKET_STATUS_OK);
	g_assert_cmpint(answer(carol, lf_online_crafting_request(carol->crafting, LF_CRAFT_ACTION_FULFIL,
	                                                          fulfil_args(dagger, "carol-dagger")), &body),
	                ==, LF_MARKET_STATUS_OK);
	{
		guint64 entry;

		g_assert_cmpuint(mailbox_count(alice, LF_MARKET_DELIVERY_CRAFTED, &entry), ==, 1);
		ticket = collect(alice, entry);
		g_assert_nonnull(ticket);
	}
	g_assert_cmpuint(mailbox_count(carol, LF_MARKET_DELIVERY_CRAFTED, NULL), ==, 0);
	realm_teardown(&realm);
}

static void
test_order_limits(void)
{
	static const gchar *const settings[] = { "crafting-max-orders", "2", "crafting-max-fee", "1000", NULL };
	Realm realm;
	g_autofree gchar *a = NULL;
	g_autofree gchar *b = NULL;
	g_autofree gchar *c = NULL;
	Player *alice;
	Player *bob;
	GVariantBuilder materials;
	GVariantDict args;

	if (!realm_setup(&realm, settings))
		return;
	alice = player_new(&realm, "alice");
	bob = blacksmith(&realm, "bob");
	deposit_gold(alice, 5000);
	grant(&realm, "alice", "iron-ore", 10);
	grant(&realm, "alice", "coal", 10);
	g_assert_cmpint(answer(alice, lf_online_crafting_post(alice->crafting, "smelt-iron", 1001, 24, NULL, NULL),
	                       NULL), ==, LF_MARKET_STATUS_PRICE);
	g_assert_cmpint(answer(alice, lf_online_crafting_post(alice->crafting, "smelt-iron", 1, 0, NULL, NULL),
	                       NULL), ==, LF_MARKET_STATUS_INVALID);
	g_assert_cmpint(answer(alice, lf_online_crafting_post(alice->crafting, "no-such-recipe", 1, 1, NULL, NULL),
	                       NULL), ==, LF_MARKET_STATUS_INVALID);
	g_assert_cmpint(answer(alice, lf_online_crafting_post(alice->crafting, "smelt-iron", 1, 1, "alice", NULL),
	                       NULL), ==, LF_MARKET_STATUS_INVALID);
	/* explicit materials must be exactly the reagents */
	g_variant_builder_init(&materials, G_VARIANT_TYPE("a{sx}"));
	g_variant_builder_add(&materials, "{sx}", "m-iron-ore-2", (gint64)1);
	g_variant_builder_add(&materials, "{sx}", "m-coal-2", (gint64)1);
	g_variant_dict_init(&args, NULL);
	g_variant_dict_insert(&args, "recipe", "s", "smelt-iron");
	g_variant_dict_insert(&args, "fee", "x", (gint64)1);
	g_variant_dict_insert(&args, "hours", "u", 1u);
	g_variant_dict_insert_value(&args, "materials", g_variant_builder_end(&materials));
	g_variant_dict_insert(&args, "intent", "s", "explicit-1");
	g_assert_cmpint(craft_args(alice, LF_CRAFT_ACTION_POST, g_variant_dict_end(&args), NULL), ==,
	                LF_MARKET_STATUS_INSUFFICIENT);
	g_assert_cmpint(held(&realm, "alice", "iron-ore", LF_ITEM_TIER_COMMON), ==, 10);

	a = post(alice, "smelt-iron", 10, 24, NULL);
	b = post(alice, "smelt-iron", 10, 1, NULL);
	g_assert_cmpint(answer(alice, lf_online_crafting_post(alice->crafting, "smelt-iron", 10, 24, NULL, NULL), NULL),
	                ==, LF_MARKET_STATUS_LIMIT);
	g_assert_cmpint(held(&realm, "alice", "iron-ore", LF_ITEM_TIER_COMMON), ==, 6);
	g_assert_cmpint(purse(alice), ==, 4980);

	/* withdrawing: everything back */
	g_assert_cmpint(craft_ask(bob, LF_CRAFT_ACTION_CANCEL, "order", a, NULL), ==, LF_MARKET_STATUS_DENIED);
	g_assert_cmpint(craft_ask(alice, LF_CRAFT_ACTION_CANCEL, "order", a, NULL), ==, LF_MARKET_STATUS_OK);
	g_assert_cmpint(held(&realm, "alice", "iron-ore", LF_ITEM_TIER_COMMON), ==, 8);
	g_assert_cmpint(purse(alice), ==, 4990);
	/* expiry: even a held order goes back to its requester */
	g_assert_cmpint(craft_ask(bob, LF_CRAFT_ACTION_CLAIM, "order", b, NULL), ==, LF_MARKET_STATUS_OK);
	realm.now += 3601;
	realm_iterate(&realm);
	lf_server_crafting_sweep(crafting_of(&realm));
	g_assert_cmpuint(lf_server_crafting_get_order_count(crafting_of(&realm)), ==, 0);
	g_assert_cmpint(held(&realm, "alice", "iron-ore", LF_ITEM_TIER_COMMON), ==, 10);
	g_assert_cmpint(held(&realm, "alice", "coal", LF_ITEM_TIER_COMMON), ==, 10);
	g_assert_cmpint(purse(alice), ==, 5000);
	g_assert_cmpint(answer(bob, lf_online_crafting_request(bob->crafting, LF_CRAFT_ACTION_FULFIL,
	                                                        fulfil_args(b, "late")), NULL),
	                ==, LF_MARKET_STATUS_NOT_FOUND);
	c = post(alice, "smelt-iron", 0, 1, NULL);
	g_assert_nonnull(c);
	realm_teardown(&realm);
}

static gboolean
both_replied(gpointer data)
{
	Waiting *pair;

	pair = (Waiting *)data;
	return replied(&pair[0]) && replied(&pair[1]);
}

/* two crafters claim one order in the same server pass: exactly one */
static void
test_concurrent_claims(void)
{
	Realm realm;
	g_autofree gchar *order = NULL;
	Waiting pair[2];
	Player *alice;
	Player *bob;
	Player *carol;
	LfMarketStatus first;
	LfMarketStatus second;
	guint round;

	if (!realm_setup(&realm, NULL))
		return;
	alice = player_new(&realm, "alice");
	bob = blacksmith(&realm, "bob");
	carol = blacksmith(&realm, "carol");
	for (round = 0; round < 3; round++) {
		g_autoptr(GVariant) entry = NULL;
		g_autofree gchar *intent_bob = g_strdup_printf("bob-%u", round);
		g_autofree gchar *intent_carol = g_strdup_printf("carol-%u", round);
		const gchar *worker;

		grant(&realm, "alice", "iron-ore", 2);
		grant(&realm, "alice", "coal", 1);
		g_free(order);
		order = post(alice, "smelt-iron", 0, 24, NULL);
		/* both requests are on the wire before the server runs a pass */
		pair[0].player = bob;
		pair[0].request = lf_online_crafting_simple(bob->crafting, LF_CRAFT_ACTION_CLAIM, "order", order, 0);
		pair[1].player = carol;
		pair[1].request = lf_online_crafting_simple(carol->crafting, LF_CRAFT_ACTION_CLAIM, "order", order, 0);
		g_assert_true(run_until(&realm, both_replied, pair, 10.0));
		first = answer(bob, pair[0].request, NULL);
		second = answer(carol, pair[1].request, NULL);
		g_assert_true((first == LF_MARKET_STATUS_OK) != (second == LF_MARKET_STATUS_OK));
		entry = lf_server_crafting_get_order(crafting_of(&realm), order);
		g_assert_true(g_variant_lookup(entry, "worker", "&s", &worker));
		g_assert_cmpstr(worker, ==, first == LF_MARKET_STATUS_OK ? "bob" : "carol");
		/* and exactly one delivers */
		g_assert_cmpint(answer(bob, lf_online_crafting_request(bob->crafting, LF_CRAFT_ACTION_FULFIL,
		                                                        fulfil_args(order, intent_bob)), NULL),
		                ==, first == LF_MARKET_STATUS_OK ? LF_MARKET_STATUS_OK : LF_MARKET_STATUS_DENIED);
		g_assert_cmpint(answer(carol, lf_online_crafting_request(carol->crafting, LF_CRAFT_ACTION_FULFIL,
		                                                          fulfil_args(order, intent_carol)), NULL),
		                ==, first == LF_MARKET_STATUS_OK ? LF_MARKET_STATUS_NOT_FOUND : LF_MARKET_STATUS_OK);
	}
	{
		gint64 ingots = 0;
		gint t;

		for (t = LF_ITEM_TIER_POOR; t <= LF_ITEM_TIER_LEGENDARY; t++)
			ingots += held(&realm, "alice", "iron-ingot", (LfItemTier)t);
		/* three orders, three ingots (a specialist could double; none here) */
		g_assert_cmpint(ingots, ==, 3);
		g_assert_cmpint(held(&realm, "alice", "iron-ore", LF_ITEM_TIER_COMMON), ==, 0);
	}
	realm_teardown(&realm);
}

static gboolean
is_gone(gpointer data)
{
	Waiting *waiting;

	waiting = (Waiting *)data;
	return lf_server_get_player_display_name(waiting->player->realm->server, waiting->player->account) == NULL;
}

/* a crafter disconnects holding an order: the claim lapses, another
 * crafter takes and delivers it, the first cannot */
static void
test_disconnect(void)
{
	Realm realm;
	g_autofree gchar *order = NULL;
	Player *alice;
	Player *bob;
	Player *carol;
	Waiting gone;

	if (!realm_setup(&realm, NULL))
		return;
	alice = player_new(&realm, "alice");
	bob = blacksmith(&realm, "bob");
	carol = blacksmith(&realm, "carol");
	grant(&realm, "alice", "iron-ore", 2);
	grant(&realm, "alice", "coal", 1);
	deposit_gold(alice, 50);
	order = post(alice, "smelt-iron", 50, 24, NULL);
	g_assert_cmpint(craft_ask(bob, LF_CRAFT_ACTION_CLAIM, "order", order, NULL), ==, LF_MARKET_STATUS_OK);
	lf_online_client_disconnect(bob->client);
	gone.player = bob;
	g_assert_true(run_until(&realm, is_gone, &gone, 10.0));
	/* still held: nobody else, and the requester cannot withdraw */
	g_assert_cmpint(craft_ask(carol, LF_CRAFT_ACTION_CLAIM, "order", order, NULL), ==, LF_MARKET_STATUS_DENIED);
	g_assert_cmpint(craft_ask(alice, LF_CRAFT_ACTION_CANCEL, "order", order, NULL), ==, LF_MARKET_STATUS_DENIED);
	/* the claim lapses */
	realm.now += 3601;
	g_assert_cmpint(craft_ask(carol, LF_CRAFT_ACTION_CLAIM, "order", order, NULL), ==, LF_MARKET_STATUS_OK);
	bob = player_again(&realm, "bob");
	g_assert_cmpint(answer(bob, lf_online_crafting_request(bob->crafting, LF_CRAFT_ACTION_FULFIL,
	                                                        fulfil_args(order, "bob-late")), NULL),
	                ==, LF_MARKET_STATUS_DENIED);
	g_assert_cmpint(answer(carol, lf_online_crafting_request(carol->crafting, LF_CRAFT_ACTION_FULFIL,
	                                                          fulfil_args(order, "carol-now")), NULL),
	                ==, LF_MARKET_STATUS_OK);
	g_assert_cmpint(purse(carol), ==, 48);
	g_assert_cmpint(purse(bob), ==, 0);
	realm_teardown(&realm);
}

/* ------------------------------------------------------------------ */
/* Writs                                                              */

static void
test_writs(void)
{
	Realm realm;
	g_autoptr(GVariant) body = NULL;
	g_autoptr(GVariant) writs = NULL;
	g_autoptr(GVariant) writ = NULL;
	Player *wren;
	const gchar *id;
	const gchar *recipe;
	gint64 reward;
	gboolean done;

	if (!realm_setup(&realm, NULL))
		return;
	wren = player_new(&realm, "wren");
	g_assert_cmpint(craft_args(wren, LF_CRAFT_ACTION_WRITS, NULL, &body), ==, LF_MARKET_STATUS_OK);
	writs = g_variant_lookup_value(body, "writs", G_VARIANT_TYPE("aa{sv}"));
	g_assert_cmpuint(g_variant_n_children(writs), ==, 0);
	g_clear_pointer(&body, g_variant_unref);
	g_clear_pointer(&writs, g_variant_unref);
	learn(wren, "blacksmithing");
	g_assert_cmpint(craft_args(wren, LF_CRAFT_ACTION_WRITS, NULL, &body), ==, LF_MARKET_STATUS_OK);
	writs = g_variant_lookup_value(body, "writs", G_VARIANT_TYPE("aa{sv}"));
	g_assert_cmpuint(g_variant_n_children(writs), ==, 1);
	writ = g_variant_get_child_value(writs, 0);
	g_assert_true(g_variant_lookup(writ, "writ", "&s", &id));
	g_assert_true(g_variant_lookup(writ, "recipe", "&s", &recipe));
	g_assert_true(g_variant_lookup(writ, "reward", "x", &reward));
	g_assert_true(g_variant_lookup(writ, "done", "b", &done));
	g_assert_false(done);
	g_assert_cmpint(reward, >, 0);
	/* a starter recipe the crafter knows */
	g_assert_true(g_strcmp0(recipe, "smelt-iron") == 0 || g_strcmp0(recipe, "reclaim-scrap") == 0);
	g_assert_cmpint(craft_ask(wren, LF_CRAFT_ACTION_WRIT, "writ", id, NULL), ==, LF_MARKET_STATUS_DENIED);
	grant(&realm, "wren", "iron-ore", 2);
	grant(&realm, "wren", "coal", 1);
	grant(&realm, "wren", "scrap-metal", 4);
	g_assert_cmpint(craft_ask(wren, LF_CRAFT_ACTION_WRIT, "writ", id, NULL), ==, LF_MARKET_STATUS_OK);
	g_assert_cmpint(purse(wren), ==, reward);
	/* the product was handed in: no ingot */
	g_assert_cmpint(held(&realm, "wren", "iron-ingot", LF_ITEM_TIER_COMMON) +
	                held(&realm, "wren", "iron-ingot", LF_ITEM_TIER_UNCOMMON), ==, 0);
	/* once a day */
	grant(&realm, "wren", "iron-ore", 2);
	grant(&realm, "wren", "coal", 1);
	grant(&realm, "wren", "scrap-metal", 4);
	g_assert_cmpint(craft_ask(wren, LF_CRAFT_ACTION_WRIT, "writ", id, NULL), ==, LF_MARKET_STATUS_DENIED);
	g_assert_cmpint(purse(wren), ==, reward);
	/* a writ of another day */
	g_assert_cmpint(craft_ask(wren, LF_CRAFT_ACTION_WRIT, "writ", "w1-blacksmithing", NULL), ==,
	                LF_MARKET_STATUS_NOT_FOUND);
	realm_teardown(&realm);
}

/* ------------------------------------------------------------------ */
/* Crashes                                                            */

/* appends planned entries to an account's crafter record (the server stopped) */
static void
plant_planned(
	Realm       *realm,
	const gchar *account,
	GVariant    *entry
){
	g_autoptr(LfServerStore) store = NULL;
	g_autoptr(GVariant) sections = NULL;
	g_autoptr(GVariant) section = NULL;
	g_autoptr(GVariant) journal = NULL;
	g_autoptr(GVariant) realm_section = NULL;
	g_autoptr(GError) error = NULL;
	GVariantBuilder entries;
	GVariantDict professions;
	GVariantDict all;
	GVariantDict crafting;
	GVariantIter iter;
	GVariant *child;

	store = lf_server_store_new(realm->store, &error);
	g_assert_no_error(error);
	realm_section = lf_server_store_load_realm(store, "x", &error);
	g_assert_no_error(error);
	sections = lf_server_store_load_record(store, LF_SERVER_RECORD_CRAFTER, account, &error);
	g_assert_no_error(error);
	section = g_variant_lookup_value(sections, "professions", G_VARIANT_TYPE_VARDICT);
	journal = g_variant_lookup_value(section, "journal", G_VARIANT_TYPE("aa{sv}"));
	g_variant_builder_init(&entries, G_VARIANT_TYPE("aa{sv}"));
	g_variant_iter_init(&iter, journal);
	while ((child = g_variant_iter_next_value(&iter)) != NULL) {
		g_variant_builder_add_value(&entries, child);
		g_variant_unref(child);
	}
	g_variant_builder_add_value(&entries, entry);
	g_variant_dict_init(&professions, section);
	g_variant_dict_insert_value(&professions, "journal", g_variant_builder_end(&entries));
	g_variant_dict_init(&all, NULL);
	g_variant_dict_insert_value(&all, "professions", g_variant_dict_end(&professions));
	g_assert_true(lf_server_store_save_record(store, LF_SERVER_RECORD_CRAFTER, account, g_variant_dict_end(&all),
	                                            &error));
	g_assert_no_error(error);
	g_variant_dict_init(&crafting, NULL);
	g_variant_dict_insert_value(&crafting, "pending", g_variant_new_strv(&account, 1));
	g_assert_true(lf_server_store_save_realm_section(store, "crafting", g_variant_dict_end(&crafting), &error));
	g_assert_no_error(error);
}

static GVariant *
resource_set(
	const gchar *a,
	gint64       na,
	const gchar *b,
	gint64       nb
){
	GVariantBuilder builder;

	g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sx}"));
	g_variant_builder_add(&builder, "{sx}", a, na);
	if (b != NULL)
		g_variant_builder_add(&builder, "{sx}", b, nb);
	return g_variant_builder_end(&builder);
}

static GVariant *
planned_convert(
	const gchar *intent,
	const gchar *op
){
	GVariantDict entry;
	GVariantDict body;

	g_variant_dict_init(&body, NULL);
	g_variant_dict_insert(&body, "text", "s", "Smelt Iron (common)");
	g_variant_dict_init(&entry, NULL);
	g_variant_dict_insert(&entry, "intent", "s", intent);
	g_variant_dict_insert(&entry, "action", "u", (guint32)LF_CRAFT_ACTION_CRAFT);
	g_variant_dict_insert(&entry, "kind", "s", "convert");
	g_variant_dict_insert(&entry, "op", "s", op);
	g_variant_dict_insert_value(&entry, "take", resource_set("m-iron-ore-2", 2, "m-coal-2", 1));
	g_variant_dict_insert_value(&entry, "give", resource_set("m-iron-ingot-2", 1, NULL, 0));
	g_variant_dict_insert_value(&entry, "body", g_variant_dict_end(&body));
	g_variant_dict_insert(&entry, "status", "s", "planned");
	g_variant_dict_insert(&entry, "created", "x", (gint64)0);
	return g_variant_dict_end(&entry);
}

static void
test_crash_planned(void)
{
	Realm realm;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *order = NULL;
	Player *wren;
	Player *alice;
	Player *bob;

	if (!realm_setup(&realm, NULL))
		return;
	wren = blacksmith(&realm, "wren");
	(void)wren;
	alice = player_new(&realm, "alice");
	bob = blacksmith(&realm, "bob");
	grant(&realm, "wren", "iron-ore", 6);
	grant(&realm, "wren", "coal", 3);
	/* an order bob holds when the server dies */
	grant(&realm, "alice", "iron-ore", 2);
	grant(&realm, "alice", "coal", 1);
	order = post(alice, "smelt-iron", 0, 24, NULL);
	g_assert_cmpint(craft_ask(bob, LF_CRAFT_ACTION_CLAIM, "order", order, NULL), ==, LF_MARKET_STATUS_OK);
	g_ptr_array_set_size(realm.players, 0);
	stop_server(&realm);

	/* (1) planned, ledger never ran: the start runs it, once */
	plant_planned(&realm, "wren", planned_convert("crash-one", "cr-test-one"));
	start_server(&realm);
	g_assert_cmpint(held(&realm, "wren", "iron-ore", LF_ITEM_TIER_COMMON), ==, 4);
	g_assert_cmpint(held(&realm, "wren", "coal", LF_ITEM_TIER_COMMON), ==, 2);
	g_assert_cmpint(held(&realm, "wren", "iron-ingot", LF_ITEM_TIER_COMMON), ==, 1);
	stop_server(&realm);
	start_server(&realm);
	g_assert_cmpint(held(&realm, "wren", "iron-ore", LF_ITEM_TIER_COMMON), ==, 4);
	g_assert_cmpint(held(&realm, "wren", "iron-ingot", LF_ITEM_TIER_COMMON), ==, 1);
	/* resolve says it was applied */
	wren = player_again(&realm, "wren");
	{
		g_autoptr(GVariant) body = NULL;
		g_autoptr(GVariant) resolved = NULL;
		g_autoptr(GVariant) entry = NULL;
		GVariantBuilder pending;
		GVariantDict args;
		gboolean applied;

		g_variant_builder_init(&pending, G_VARIANT_TYPE("a(us)"));
		g_variant_builder_add(&pending, "(us)", (guint32)LF_CRAFT_ACTION_CRAFT, "crash-one");
		g_variant_dict_init(&args, NULL);
		g_variant_dict_insert_value(&args, "pending", g_variant_builder_end(&pending));
		g_assert_cmpint(craft_args(wren, LF_CRAFT_ACTION_RESOLVE, g_variant_dict_end(&args), &body), ==,
		                LF_MARKET_STATUS_OK);
		resolved = g_variant_lookup_value(body, "resolved", G_VARIANT_TYPE("aa{sv}"));
		entry = g_variant_get_child_value(resolved, 0);
		g_assert_true(g_variant_lookup(entry, "applied", "b", &applied));
		g_assert_true(applied);
	}
	g_ptr_array_set_size(realm.players, 0);
	stop_server(&realm);

	/* (2) planned, ledger already ran (the crash came after it): nothing twice */
	{
		g_autoptr(LrgMmoStore) backend = NULL;
		g_autoptr(LrgMmoMarket) ledger = NULL;
		g_autoptr(GVariant) take = g_variant_ref_sink(resource_set("m-iron-ore-2", 2, "m-coal-2", 1));
		g_autoptr(GVariant) give = g_variant_ref_sink(resource_set("m-iron-ingot-2", 1, NULL, 0));

		backend = lrg_mmo_store_new(realm.store, &error);
		g_assert_no_error(error);
		ledger = lrg_mmo_market_new(backend);
		g_assert_true(lrg_mmo_market_convert(ledger, "wren", take, give, NULL, NULL, NULL, "cr-test-two", &error));
		g_assert_no_error(error);
	}
	plant_planned(&realm, "wren", planned_convert("crash-two", "cr-test-two"));
	start_server(&realm);
	g_assert_cmpint(held(&realm, "wren", "iron-ore", LF_ITEM_TIER_COMMON), ==, 2);
	g_assert_cmpint(held(&realm, "wren", "iron-ingot", LF_ITEM_TIER_COMMON), ==, 2);
	stop_server(&realm);

	/* (3) a planned fulfil whose claim lapsed meanwhile: refused, nothing moves */
	{
		GVariantDict entry;

		g_variant_dict_init(&entry, NULL);
		g_variant_dict_insert(&entry, "intent", "s", "crash-three");
		g_variant_dict_insert(&entry, "action", "u", (guint32)LF_CRAFT_ACTION_FULFIL);
		g_variant_dict_insert(&entry, "kind", "s", "fulfil");
		g_variant_dict_insert(&entry, "op", "s", "ful-test-three");
		g_variant_dict_insert(&entry, "order", "s", order);
		g_variant_dict_insert(&entry, "requester", "s", "alice");
		g_variant_dict_insert_value(&entry, "give", resource_set("m-iron-ingot-2", 1, NULL, 0));
		g_variant_dict_insert(&entry, "status", "s", "planned");
		g_variant_dict_insert(&entry, "created", "x", (gint64)0);
		plant_planned(&realm, "bob", g_variant_dict_end(&entry));
	}
	realm.now += 3601;
	start_server(&realm);
	g_assert_cmpint(held(&realm, "alice", "iron-ingot", LF_ITEM_TIER_COMMON), ==, 0);
	g_assert_cmpuint(lf_server_crafting_get_order_count(crafting_of(&realm)), ==, 1);
	/* the order expires back to alice in the end */
	realm.now += 24 * 3600;
	lf_server_crafting_sweep(crafting_of(&realm));
	g_assert_cmpint(held(&realm, "alice", "iron-ore", LF_ITEM_TIER_COMMON), ==, 2);
	g_assert_cmpint(held(&realm, "alice", "coal", LF_ITEM_TIER_COMMON), ==, 1);
	realm_teardown(&realm);
}

/* the board after a crash: an entry never created, an order fulfilled
 * in the ledger but still listed */
static void
test_crash_board(void)
{
	Realm realm;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *order = NULL;
	g_autofree gchar *ticket = NULL;
	Player *alice;
	Player *bob;

	if (!realm_setup(&realm, NULL))
		return;
	alice = player_new(&realm, "alice");
	bob = blacksmith(&realm, "bob");
	grant(&realm, "alice", "iron-ingot", 2);
	order = post(alice, "iron-dagger", 0, 24, NULL);
	g_assert_cmpint(craft_ask(bob, LF_CRAFT_ACTION_CLAIM, "order", order, NULL), ==, LF_MARKET_STATUS_OK);
	g_ptr_array_set_size(realm.players, 0);
	stop_server(&realm);
	{
		g_autoptr(LfServerStore) store = NULL;
		g_autoptr(GVariant) sections = NULL;
		g_autoptr(GVariant) orders = NULL;
		g_autoptr(GVariant) entries = NULL;
		g_autoptr(LrgMmoMarket) ledger = NULL;
		g_autoptr(LfMarketItem) item = NULL;
		g_autoptr(GVariant) state = NULL;
		g_autoptr(GVariant) record = NULL;
		g_autoptr(GVariant) normal = NULL;
		g_autoptr(GBytes) metadata = NULL;
		g_autofree gchar *digest = NULL;
		GVariantBuilder list;
		GVariantDict pending;
		GVariantDict section;
		GVariantDict all;
		GVariantIter iter;
		GVariant *child;

		/* the ledger fulfilled the order (the crash came before the board) */
		store = lf_server_store_new(realm.store, &error);
		g_assert_no_error(error);
		{
			g_autoptr(GVariant) loaded = lf_server_store_load_realm(store, "x", NULL);

			g_assert_nonnull(loaded);
		}
		ledger = lrg_mmo_market_new((LrgMmoStore *)lf_server_store_get_backend(store));
		lrg_mmo_market_set_clock(ledger, test_clock, &realm, NULL);
		digest = g_compute_checksum_for_string(G_CHECKSUM_SHA1, order, -1);
		ticket = g_strconcat("c", digest, NULL);
		state = g_variant_ref_sink(lf_craft_ticket_new("iron-dagger", LF_ITEM_TIER_COMMON, 1, FALSE, 7, "bob"));
		item = lf_market_item_new(state, "Iron Dagger", 0, 0, LF_ITEM_TIER_COMMON, "none", 0);
		lf_market_item_set_id(item, ticket);
		record = g_variant_ref_sink(lf_market_item_to_variant(item));
		normal = g_variant_get_normal_form(record);
		metadata = g_variant_get_data_as_bytes(normal);
		g_assert_true(lrg_mmo_market_order_fulfil(ledger, "bob", order, NULL, ticket, "crafted", metadata,
		                                          "ful-crash-board", &error));
		g_assert_no_error(error);

		/* and a board entry written but never created */
		sections = lf_server_store_load_record(store, LF_SERVER_RECORD_BOARD, "realm", &error);
		g_assert_no_error(error);
		orders = g_variant_lookup_value(sections, "orders", G_VARIANT_TYPE_VARDICT);
		entries = g_variant_lookup_value(orders, "entries", G_VARIANT_TYPE("aa{sv}"));
		g_variant_builder_init(&list, G_VARIANT_TYPE("aa{sv}"));
		g_variant_iter_init(&iter, entries);
		while ((child = g_variant_iter_next_value(&iter)) != NULL) {
			g_variant_builder_add_value(&list, child);
			g_variant_unref(child);
		}
		g_variant_dict_init(&pending, NULL);
		g_variant_dict_insert(&pending, "order", "s", "o-never-created");
		g_variant_dict_insert(&pending, "requester", "s", "alice");
		g_variant_dict_insert(&pending, "recipe", "s", "smelt-iron");
		g_variant_dict_insert(&pending, "expiry", "x", realm.now + 3600);
		g_variant_dict_insert(&pending, "pending", "b", TRUE);
		g_variant_builder_add_value(&list, g_variant_dict_end(&pending));
		g_variant_dict_init(&section, NULL);
		g_variant_dict_insert_value(&section, "entries", g_variant_builder_end(&list));
		g_variant_dict_init(&all, NULL);
		g_variant_dict_insert_value(&all, "orders", g_variant_dict_end(&section));
		g_assert_true(lf_server_store_save_record(store, LF_SERVER_RECORD_BOARD, "realm",
		                                            g_variant_dict_end(&all), &error));
		g_assert_no_error(error);
	}
	start_server(&realm);
	g_assert_cmpuint(lf_server_crafting_get_order_count(crafting_of(&realm)), ==, 0);
	alice = player_again(&realm, "alice");
	g_assert_cmpuint(mailbox_count(alice, LF_MARKET_DELIVERY_CRAFTED, NULL), ==, 1);
	g_ptr_array_set_size(realm.players, 0);
	stop_server(&realm);
	start_server(&realm);
	alice = player_again(&realm, "alice");
	g_assert_cmpuint(mailbox_count(alice, LF_MARKET_DELIVERY_CRAFTED, NULL), ==, 1);
	(void)bob;
	realm_teardown(&realm);
}

/* ------------------------------------------------------------------ */
/* Pieces                                                             */

static void
test_wire_and_helpers(void)
{
	g_autoptr(GError) error = NULL;
	g_autoptr(GVariant) good = NULL;
	g_autoptr(GBytes) frame = NULL;
	g_autoptr(GVariant) decoded = NULL;
	g_autoptr(GVariant) ticket = NULL;
	g_autofree gchar *resource = NULL;
	g_autofree gchar *material = NULL;
	GVariantDict args;
	const gchar *recipe;
	LfItemTier tier;
	guint opcode;
	guint64 sequence;
	gint count;
	guint64 seed;

	g_variant_dict_init(&args, NULL);
	g_variant_dict_insert(&args, "recipe", "s", "smelt-iron");
	good = g_variant_ref_sink(g_variant_new("(tu@a{sv})", (guint64)3, (guint32)LF_CRAFT_ACTION_CRAFT,
	                                        g_variant_dict_end(&args)));
	frame = lf_online_encode(LF_ONLINE_OPCODE_CRAFT, 1, good, &error);
	g_assert_no_error(error);
	decoded = lf_online_decode(frame, TRUE, &opcode, &sequence, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(opcode, ==, LF_ONLINE_OPCODE_CRAFT);
	g_assert_true(g_variant_equal(decoded, good));
	g_assert_true(lf_online_opcode_is_from_client(LF_ONLINE_OPCODE_CRAFT));
	g_assert_false(lf_online_opcode_is_from_client(LF_ONLINE_OPCODE_CRAFT_REPLY));

#define REFUSED(op, text) \
	G_STMT_START { \
		g_autoptr(GVariant) bad = g_variant_parse(NULL, text, NULL, NULL, &error); \
		g_assert_no_error(error); \
		g_assert_false(lf_online_validate(op, bad, &error)); \
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA); \
		g_clear_error(&error); \
	} G_STMT_END

	REFUSED(LF_ONLINE_OPCODE_CRAFT, "(uint64 0, uint32 0, @a{sv} {})");
	REFUSED(LF_ONLINE_OPCODE_CRAFT, "(uint64 1, uint32 18, @a{sv} {})");
	REFUSED(LF_ONLINE_OPCODE_CRAFT, "(uint64 1, uint32 99, @a{sv} {})");
	REFUSED(LF_ONLINE_OPCODE_CRAFT, "(uint64 1, uint32 0, {'bad key!': <1>})");
	REFUSED(LF_ONLINE_OPCODE_CRAFT_REPLY, "(uint64 1, uint32 21, uint32 0, @a{sv} {})");
	REFUSED(LF_ONLINE_OPCODE_CRAFT_REPLY, "(uint64 1, uint32 0, uint32 11, @a{sv} {})");
#undef REFUSED

	/* realm material resources */
	resource = lf_craft_material_resource("iron-ore", LF_ITEM_TIER_RARE);
	g_assert_cmpstr(resource, ==, "m-iron-ore-4");
	g_assert_true(lf_craft_resource_parse(resource, &material, &tier));
	g_assert_cmpstr(material, ==, "iron-ore");
	g_assert_cmpint(tier, ==, LF_ITEM_TIER_RARE);
	g_assert_null(lf_craft_material_resource("iron ore", LF_ITEM_TIER_RARE));
	g_assert_null(lf_craft_material_resource("iron-ore", LF_ITEM_TIER_NONE));
	g_assert_false(lf_craft_resource_parse("coins", NULL, NULL));
	g_assert_false(lf_craft_resource_parse("m-iron-ore-9", NULL, NULL));
	g_assert_false(lf_craft_resource_parse("m--3", NULL, NULL));

	/* tickets */
	ticket = g_variant_ref_sink(lf_craft_ticket_new("iron-dagger", LF_ITEM_TIER_EPIC, 2, TRUE, 99, "Wren"));
	g_assert_true(lf_craft_ticket_parse(ticket, &recipe, &tier, &count, &seed));
	g_assert_cmpstr(recipe, ==, "iron-dagger");
	g_assert_cmpint(tier, ==, LF_ITEM_TIER_EPIC);
	g_assert_cmpint(count, ==, 2);
	g_assert_cmpuint(seed, ==, 99);
	{
		g_autoptr(GVariant) bad = g_variant_ref_sink(g_variant_new_parsed("{'product': <'x'>}"));

		g_assert_false(lf_craft_ticket_parse(bad, NULL, NULL, NULL, NULL));
	}
}

/* ------------------------------------------------------------------ */
/* Where: gather spots and stations (the integration's seam)          */

/* a gather of iron-vein with @intent and the node at @offset from the feet */
static LfMarketStatus
gather_at(
	Player      *player,
	const gchar *intent,
	gdouble      dx,
	gdouble      dy,
	gdouble      dz
){
	GVariantDict args;

	g_variant_dict_init(&args, NULL);
	g_variant_dict_insert(&args, "node", "s", "iron-vein");
	g_variant_dict_insert(&args, "intent", "s", intent);
	g_variant_dict_insert(&args, "offset", "(ddd)", dx, dy, dz);
	return craft_args(player, LF_CRAFT_ACTION_GATHER, g_variant_dict_end(&args), NULL);
}

static void
test_where(void)
{
	g_autoptr(LfServerCraftingPlaces) places = NULL;
	g_autoptr(GError) error = NULL;
	GVariantBuilder spots;
	GVariantDict room;
	Realm realm;
	Player *wren;

	if (!realm_setup(&realm, NULL))
		return;
	places = lf_server_crafting_places_new();
	/* a dungeon with two gather spots, a smithy, the open country */
	g_variant_builder_init(&spots, G_VARIANT_TYPE("a(ddd)"));
	g_variant_builder_add(&spots, "(ddd)", 3.0, 0.0, 10.0);
	g_variant_builder_add(&spots, "(ddd)", 40.0, 0.0, 40.0);
	g_variant_dict_init(&room, NULL);
	g_variant_dict_insert(&room, "place", "s", "dungeon");
	g_variant_dict_insert(&room, "building", "i", (gint32)-1);
	g_variant_dict_insert_value(&room, "spots", g_variant_builder_end(&spots));
	g_assert_true(lf_server_crafting_places_set_room(places, "dungeon:5,5", g_variant_dict_end(&room), &error));
	g_assert_no_error(error);
	g_variant_dict_init(&room, NULL);
	g_variant_dict_insert(&room, "place", "s", "interior");
	g_variant_dict_insert(&room, "building", "i", (gint32)LF_BUILDING_TYPE_WEAPON_SMITH);
	g_assert_true(lf_server_crafting_places_set_room(places, "interior:5,5:1,1:0", g_variant_dict_end(&room),
	                                                 &error));
	g_variant_dict_init(&room, NULL);
	g_variant_dict_insert(&room, "place", "s", "exterior");
	g_variant_dict_insert(&room, "building", "i", (gint32)-1);
	g_assert_true(lf_server_crafting_places_set_room(places, ROOM, g_variant_dict_end(&room), &error));
	/* malformed descriptions are refused */
	g_variant_dict_init(&room, NULL);
	g_variant_dict_insert(&room, "place", "s", "sky");
	g_variant_dict_insert(&room, "building", "i", (gint32)-1);
	g_assert_false(lf_server_crafting_places_set_room(places, "dungeon:6,6", g_variant_dict_end(&room), &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_false(lf_server_crafting_places_set_room(places, "nowhere", NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	lf_server_crafting_set_world(crafting_of(&realm), LF_SERVER_CRAFTING_WORLD(places));

	wren = blacksmith(&realm, "wren");
	learn(wren, "mining");
	/* outside: veins grow in dungeons only; no forge in the open */
	g_assert_cmpint(gather_at(wren, "w-out", 3.0, 0.0, 0.0), ==, LF_MARKET_STATUS_DENIED);
	grant(&realm, "wren", "iron-ore", 2);
	grant(&realm, "wren", "coal", 1);
	g_assert_cmpint(craft_ask(wren, LF_CRAFT_ACTION_CRAFT, "recipe", "smelt-iron", NULL), ==, LF_MARKET_STATUS_DENIED);
	g_assert_cmpint(held(&realm, "wren", "iron-ore", LF_ITEM_TIER_COMMON), ==, 2);

	/* in the dungeon: the spot by the feet, once until it grows back */
	g_assert_true(lf_online_client_enter(wren->client, "dungeon:5,5", 0.0, 0.0, 10.0, 0.0));
	g_assert_cmpint(craft_ask(wren, LF_CRAFT_ACTION_GATHER, "node", "iron-vein", NULL), ==, LF_MARKET_STATUS_DENIED);
	g_assert_cmpint(gather_at(wren, "w-far", 30.0, 0.0, 0.0), ==, LF_MARKET_STATUS_DENIED);
	g_assert_cmpint(gather_at(wren, "w-none", -3.0, 0.0, 0.0), ==, LF_MARKET_STATUS_DENIED);
	g_assert_cmpint(gather_at(wren, "w-one", 3.0, 0.0, 0.0), ==, LF_MARKET_STATUS_OK);
	g_assert_cmpint(gather_at(wren, "w-two", 3.2, 0.0, 0.3), ==, LF_MARKET_STATUS_RATE_LIMITED);
	/* the repeat of a carried-out intent is still answered as before */
	g_assert_cmpint(gather_at(wren, "w-one", 3.0, 0.0, 0.0), ==, LF_MARKET_STATUS_OK);
	/* 24 game hours on a realm clock of 12: two real hours */
	realm.now += 7199;
	g_assert_cmpint(gather_at(wren, "w-three", 3.0, 0.0, 0.0), ==, LF_MARKET_STATUS_RATE_LIMITED);
	realm.now += 2;
	g_assert_cmpint(gather_at(wren, "w-four", 3.0, 0.0, 0.0), ==, LF_MARKET_STATUS_OK);
	/* a spot elsewhere in the dungeon is out of reach from here */
	g_assert_true(lf_online_client_enter(wren->client, "dungeon:5,5", 39.0, 0.0, 40.0, 0.0));
	g_assert_cmpint(gather_at(wren, "w-five", 1.0, 0.0, 0.0), ==, LF_MARKET_STATUS_OK);

	/* in the smithy the forge is at hand */
	g_assert_true(lf_online_client_enter(wren->client, "interior:5,5:1,1:0", 0.0, 0.0, 0.0, 0.0));
	{
		gint64 ingots;
		guint t;

		g_assert_cmpint(craft_ask(wren, LF_CRAFT_ACTION_CRAFT, "recipe", "smelt-iron", NULL), ==,
		                LF_MARKET_STATUS_OK);
		ingots = 0;
		for (t = LF_ITEM_TIER_POOR; t <= LF_ITEM_TIER_LEGENDARY; t++)
			ingots += held(&realm, "wren", "iron-ingot", (LfItemTier)t);
		g_assert_cmpint(ingots, >=, 1);
	}
	/* an unknown room checks nothing, as without a world */
	g_assert_true(lf_online_client_enter(wren->client, "dungeon:7,7", 0.0, 0.0, 0.0, 0.0));
	realm.now += 6;
	g_assert_cmpint(craft_ask(wren, LF_CRAFT_ACTION_GATHER, "node", "iron-vein", NULL), ==, LF_MARKET_STATUS_OK);
	realm_teardown(&realm);
}

/* the gaps unit: stations standing in a room (described, or placed by a
 * server mod) count within reach, as a building's do */
static void
test_placed_stations(void)
{
	g_autoptr(LfServerCraftingPlaces) places = NULL;
	g_autoptr(GError) error = NULL;
	GVariantBuilder stations;
	GVariantDict room;
	const gdouble near[3] = { 1.0, 0.0, 10.0 };
	const gdouble far[3] = { 50.0, 0.0, 10.0 };
	Realm realm;
	Player *wren;

	if (!realm_setup(&realm, NULL))
		return;
	places = lf_server_crafting_places_new();
	g_variant_dict_init(&room, NULL);
	g_variant_dict_insert(&room, "place", "s", "exterior");
	g_variant_dict_insert(&room, "building", "i", (gint32)-1);
	g_assert_true(lf_server_crafting_places_set_room(places, ROOM, g_variant_dict_end(&room), &error));
	g_assert_no_error(error);
	/* a dungeon with a forge standing in it (described) */
	g_variant_builder_init(&stations, G_VARIANT_TYPE("a(sddd)"));
	g_variant_builder_add(&stations, "(sddd)", "forge", 2.0, 0.0, 10.0);
	g_variant_dict_init(&room, NULL);
	g_variant_dict_insert(&room, "place", "s", "dungeon");
	g_variant_dict_insert(&room, "building", "i", (gint32)-1);
	g_variant_dict_insert_value(&room, "stations", g_variant_builder_end(&stations));
	g_assert_true(lf_server_crafting_places_set_room(places, "dungeon:5,5", g_variant_dict_end(&room), &error));
	g_assert_no_error(error);
	/* a malformed stations list is refused */
	g_variant_dict_init(&room, NULL);
	g_variant_dict_insert(&room, "place", "s", "dungeon");
	g_variant_dict_insert(&room, "building", "i", (gint32)-1);
	g_variant_dict_insert_value(&room, "stations", g_variant_new_parsed("[('', 1.0, 0.0, 0.0)]"));
	g_assert_false(lf_server_crafting_places_set_room(places, "dungeon:6,6", g_variant_dict_end(&room), &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	lf_server_crafting_set_world(crafting_of(&realm), LF_SERVER_CRAFTING_WORLD(places));

	wren = blacksmith(&realm, "wren");
	grant(&realm, "wren", "iron-ore", 8);
	grant(&realm, "wren", "coal", 4);

	/* --- in the open: no forge --- */
	g_assert_cmpint(craft_ask(wren, LF_CRAFT_ACTION_CRAFT, "recipe", "smelt-iron", NULL), ==, LF_MARKET_STATUS_DENIED);
	/* --- a mod places one beside the player: at hand --- */
	g_assert_true(lf_server_crafting_place_station(crafting_of(&realm), ROOM, "forge", near, &error));
	g_assert_no_error(error);
	g_assert_cmpint(craft_ask(wren, LF_CRAFT_ACTION_CRAFT, "recipe", "smelt-iron", NULL), ==, LF_MARKET_STATUS_OK);
	/* --- taken away: none again; one far off does not count --- */
	g_assert_cmpuint(lf_server_crafting_clear_stations(crafting_of(&realm), ROOM), ==, 1);
	g_assert_true(lf_server_crafting_place_station(crafting_of(&realm), ROOM, "forge", far, &error));
	realm.now += 10;
	g_assert_cmpint(craft_ask(wren, LF_CRAFT_ACTION_CRAFT, "recipe", "smelt-iron", NULL), ==, LF_MARKET_STATUS_DENIED);
	/* --- refusals: an unknown station, a bad room --- */
	g_assert_false(lf_server_crafting_place_station(crafting_of(&realm), ROOM, "teleporter", near, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	g_assert_false(lf_server_crafting_place_station(crafting_of(&realm), "nowhere", "forge", near, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	/* --- the described forge in the dungeon --- */
	g_assert_true(lf_online_client_enter(wren->client, "dungeon:5,5", 0.0, 0.0, 10.0, 0.0));
	realm.now += 10;
	g_assert_cmpint(craft_ask(wren, LF_CRAFT_ACTION_CRAFT, "recipe", "smelt-iron", NULL), ==, LF_MARKET_STATUS_OK);
	realm_teardown(&realm);
}

int
main(
	int    argc,
	char **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);
	g_setenv("GIO_USE_PROXY_RESOLVER", "dummy", TRUE);

	g_test_add_func("/online/crafting/professions", test_professions);
	g_test_add_func("/online/crafting/closed", test_closed);
	g_test_add_func("/online/crafting/gather", test_gather);
	g_test_add_func("/online/crafting/where", test_where);
	g_test_add_func("/online/crafting/placed-stations", test_placed_stations);
	g_test_add_func("/online/crafting/craft", test_craft);
	g_test_add_func("/online/crafting/materials", test_materials);
	g_test_add_func("/online/crafting/orders", test_orders);
	g_test_add_func("/online/crafting/order-limits", test_order_limits);
	g_test_add_func("/online/crafting/concurrent-claims", test_concurrent_claims);
	g_test_add_func("/online/crafting/disconnect", test_disconnect);
	g_test_add_func("/online/crafting/writs", test_writs);
	g_test_add_func("/online/crafting/crash-planned", test_crash_planned);
	g_test_add_func("/online/crafting/crash-board", test_crash_board);
	g_test_add_func("/online/crafting/wire", test_wire_and_helpers);
	return g_test_run();
}
