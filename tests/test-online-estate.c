/*
 * test-online-estate.c - online real estate, player businesses,
 *                        investments between players and the wagon
 *                        warden on a local test realm (M18, U18.3)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hermetic like test-online-server.c: a self-signed certificate, a
 * server on 127.0.0.1 with a store in a temporary directory, clients in
 * the same process.  The estate's clock is fixed (lf_server_estate_set_
 * clock()) so weeks pass at once.  Every test checks the purses of
 * everyone involved after refusals too: a refused request moves nothing.
 *
 * What is checked:
 *   - claiming from the realm over the wire: appraise, a changed price
 *     refused, the claim, a second claimant, a guest;
 *   - sales between players: a sale addressed to one buyer, the price
 *     checked, the realm's cut, a retried purchase after a lost answer
 *     paying once, the seller told;
 *   - two buyers at once: one deed, one payment;
 *   - leases: rent collected while owner and tenant are offline, the
 *     owner told at its next log-in, arrears ending a lease;
 *   - businesses: opening, staff, weeks run by the sweep with profit
 *     paid to the owner and dividends to an investor, a business on a
 *     sold building closing, a restart that repeats a week without
 *     paying twice;
 *   - the wagon warden: parking beside the player only, the wagon shown
 *     in its room while players are there, strangers turned away, keys,
 *     towing and the fee (a retried fetch answered, never charged twice);
 *   - the cargo the realm holds (the M18 integration): loaded once per
 *     intent through the item authority, a bad item, someone else's
 *     wagon, a stranger refused, a key holder taking once, the cargo
 *     across a restart and handed back on unparking;
 *   - malformed requests: bad arguments answered "invalid", a request
 *     that breaks the wire's rules refused as a protocol error;
 *   - lf.realty in a headless game without the online feature: every
 *     request returns 0, bad arguments raise;
 *   - the gaps unit (G2): a business's hires stand in its building's
 *     interior while a player is there (non-combatant entities with the
 *     clerks' look on the player's client), and leave with the player.
 */

#include <librefall.h>
#include <libregnum.h>

#include <math.h>
#include <string.h>
#include <glib/gstdio.h>
#include "fixtures/lf-test-m3.h"
#include "fixtures/lf-test-session.h"
#include "fixtures/lf-test-world.h"
#include "estate/lf-estate-private.h"

#define PASSWORD "correct horse battery staple"

/* a fixed estate clock: a Monday in 2026, a whole number of weeks */
#define T0   (G_GINT64_CONSTANT(1790000000))
#define WEEK (G_GINT64_CONSTANT(86400))

typedef struct {
	gchar          *dir;
	gchar          *cert;
	gchar          *key;
	gchar          *store;
	LfServerConfig *config;
	LfServer       *server;
	GPtrArray      *clients;   /* LfOnlineClient* */
	GPtrArray      *notices;   /* gchar*, every notice any client got */
} Realm;

typedef gboolean (*Condition) (gpointer data);

static void
realm_iterate(Realm *realm)
{
	guint i;

	g_main_context_iteration(NULL, FALSE);
	for (i = 0; i < realm->clients->len; i++)
		lf_online_client_iterate((LfOnlineClient *)g_ptr_array_index(realm->clients, i));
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
		g_usleep(1000);
	}
	return TRUE;
}

static gboolean
settled(gpointer data)
{
	LfOnlineState state;

	state = lf_online_client_get_state(LF_ONLINE_CLIENT(data));
	return state == LF_ONLINE_STATE_ONLINE || state == LF_ONLINE_STATE_REFUSED ||
	       state == LF_ONLINE_STATE_FAILED || state == LF_ONLINE_STATE_OFFLINE;
}

static void
start_server(Realm *realm)
{
	g_autoptr(GError) error = NULL;

	realm->server = lf_server_new(realm->config, &error);
	g_assert_no_error(error);
	g_assert_true(lf_server_start(realm->server, &error));
	g_assert_no_error(error);
	lf_server_estate_set_clock(lf_server_get_estate(realm->server), T0);
}

static gboolean
realm_setup(Realm *realm)
{
	g_autoptr(GError) error = NULL;

	memset(realm, 0, sizeof(*realm));
	realm->dir = g_dir_make_tmp("lf-estate-XXXXXX", &error);
	g_assert_no_error(error);
	realm->clients = g_ptr_array_new_with_free_func(g_object_unref);
	realm->notices = g_ptr_array_new_with_free_func(g_free);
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
	             "tls-certificate", realm->cert, "tls-key", realm->key,
	             "realm-name", "Estate Realm", "auth-burst", 50u, "auth-rate", 50.0,
	             "estate-week-seconds", (guint)WEEK, NULL);
	start_server(realm);
	return TRUE;
}

static void
stop_server(Realm *realm)
{
	guint i;

	for (i = 0; i < realm->clients->len; i++)
		lf_online_client_disconnect((LfOnlineClient *)g_ptr_array_index(realm->clients, i));
	g_ptr_array_set_size(realm->clients, 0);
	if (realm->server != NULL) {
		lf_server_stop(realm->server);
		g_clear_object(&realm->server);
	}
	while (g_main_context_pending(NULL))
		g_main_context_iteration(NULL, FALSE);
}

static void
realm_teardown(Realm *realm)
{
	if (realm->clients != NULL)
		stop_server(realm);
	g_clear_pointer(&realm->clients, g_ptr_array_unref);
	g_clear_pointer(&realm->notices, g_ptr_array_unref);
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
on_notice(
	LfOnlineClient *client,
	gint            kind,
	const gchar    *text,
	gpointer        user_data
){
	(void)client;
	(void)kind;
	g_ptr_array_add((GPtrArray *)user_data, g_strdup(text));
}

/* a client logged in as @account (registered on first use) */
static LfOnlineClient *
login(
	Realm       *realm,
	const gchar *account,
	gboolean     create
){
	g_autoptr(GError) error = NULL;
	LfOnlineClient *client;
	g_autofree gchar *display = NULL;

	client = lf_online_client_new();
	g_assert_true(lf_online_client_set_trust_file(client, realm->cert, &error));
	g_ptr_array_add(realm->clients, client);
	g_signal_connect(client, "notice", G_CALLBACK(on_notice), realm->notices);
	display = g_strdup_printf("%c%s", g_ascii_toupper(account[0]), account + 1);
	g_assert_true(lf_online_client_connect(client, "localhost", lf_server_get_port(realm->server),
	                                       create ? LF_ONLINE_MODE_REGISTER : LF_ONLINE_MODE_LOGIN,
	                                       account, PASSWORD, display, NULL));
	g_assert_true(run_until(realm, settled, client, 30.0));
	g_assert_cmpint(lf_online_client_get_state(client), ==, LF_ONLINE_STATE_ONLINE);
	return client;
}

static void
logout(
	Realm          *realm,
	LfOnlineClient *client
){
	gint64 deadline;

	lf_online_client_disconnect(client);
	g_ptr_array_remove(realm->clients, client);
	/* the server drops the peer (and saves the profile) */
	deadline = g_get_monotonic_time() + 2 * G_USEC_PER_SEC;
	while (g_get_monotonic_time() < deadline) {
		realm_iterate(realm);
		g_usleep(1000);
	}
}

typedef struct {
	LfOnlineEstate *estate;
	guint64         id;
} Pending;

static gboolean
answered(gpointer data)
{
	Pending *p;

	p = (Pending *)data;
	return lf_online_estate_get_reply(p->estate, p->id, NULL, NULL);
}

/* a request over the wire, waited for */
static LfOnlineEstateStatus
ask(
	Realm                 *realm,
	LfOnlineEstate        *estate,
	guint64                id,
	GVariant             **result
){
	LfOnlineEstateStatus status;
	Pending p;

	g_assert_cmpuint(id, !=, 0);
	p.estate = estate;
	p.id = id;
	g_assert_true(run_until(realm, answered, &p, 10.0));
	g_assert_true(lf_online_estate_get_reply(estate, id, &status, result));
	return status;
}

static LfServerEstate *
estate_of(Realm *realm)
{
	return lf_server_get_estate(realm->server);
}

static void
grant(
	Realm       *realm,
	const gchar *account,
	gint64       coins
){
	g_autoptr(GError) error = NULL;
	g_autofree gchar *op = g_strdup_printf("test-%s-%" G_GINT64_FORMAT, account, coins);

	g_assert_true(lf_server_estate_grant(estate_of(realm), account, coins, op, &error));
	g_assert_no_error(error);
}

static gint64
purse(
	Realm       *realm,
	const gchar *account
){
	return lf_server_estate_get_purse(estate_of(realm), account);
}

/* a direct call, for the server's own view and offline accounts */
static LfOnlineEstateStatus
call(
	Realm       *realm,
	const gchar *account,
	guint        action,
	GVariant    *args,
	GVariant   **result
){
	return (LfOnlineEstateStatus)lf_server_estate_call(estate_of(realm), account, action, args, result);
}

/* the arguments of a cottage in Daggerfall's world (invented key) */
static GVariant *
building_args(
	gint         key,
	gint64       price,
	const gchar *intent
){
	GVariantDict dict;

	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "map-x", "i", 207);
	g_variant_dict_insert(&dict, "map-y", "i", 213);
	g_variant_dict_insert(&dict, "building-key", "i", key);
	g_variant_dict_insert(&dict, "building-type", "i", (gint)LF_BUILDING_TYPE_HOUSE2);
	g_variant_dict_insert(&dict, "quality", "i", 10);
	g_variant_dict_insert(&dict, "region", "i", 17);
	g_variant_dict_insert(&dict, "town-type", "i", (gint)LF_LOCATION_TYPE_TOWN_CITY);
	g_variant_dict_insert(&dict, "name", "s", "Cottage by the gate");
	if (price >= 0)
		g_variant_dict_insert(&dict, "price", "x", price);
	if (intent != NULL)
		g_variant_dict_insert(&dict, "intent", "s", intent);
	return g_variant_dict_end(&dict);
}

static gint64
appraise(
	Realm       *realm,
	const gchar *account,
	gint         key
){
	g_autoptr(GVariant) result = NULL;
	gint64 price;

	g_assert_cmpint(call(realm, account, LF_ONLINE_ESTATE_ACTION_APPRAISE, building_args(key, -1, NULL),
	                     &result), ==, LF_ONLINE_ESTATE_STATUS_OK);
	g_assert_true(g_variant_lookup(result, "price", "x", &price));
	g_assert_cmpint(price, >, 0);
	return price;
}

/* claims building @key for @account directly; its deed id */
static gchar *
claim(
	Realm       *realm,
	const gchar *account,
	gint         key
){
	g_autoptr(GVariant) result = NULL;
	g_autofree gchar *intent = g_strdup_printf("claim-%d", key);
	gchar *deed = NULL;

	g_assert_cmpint(call(realm, account, LF_ONLINE_ESTATE_ACTION_CLAIM,
	                     building_args(key, appraise(realm, account, key), intent), &result),
	                ==, LF_ONLINE_ESTATE_STATUS_OK);
	g_assert_true(g_variant_lookup(result, "deed", "s", &deed));
	return deed;
}

/* what the market shows of @deed: its @key ("terms" or "lease-terms") */
static gchar *
seen(
	Realm       *realm,
	const gchar *deed,
	const gchar *list,
	const gchar *key
){
	g_autoptr(GVariant) result = NULL;
	g_autoptr(GVariant) views = NULL;
	GVariantIter iter;
	GVariant *view;
	gchar *terms = NULL;

	g_assert_cmpint(call(realm, "olga", LF_ONLINE_ESTATE_ACTION_MARKET, NULL, &result),
	                ==, LF_ONLINE_ESTATE_STATUS_OK);
	views = g_variant_lookup_value(result, list, G_VARIANT_TYPE("aa{sv}"));
	g_assert_nonnull(views);
	g_variant_iter_init(&iter, views);
	while (terms == NULL && (view = g_variant_iter_next_value(&iter)) != NULL) {
		const gchar *id;

		if (g_variant_lookup(view, "deed", "&s", &id) && g_strcmp0(id, deed) == 0)
			g_assert_true(g_variant_lookup(view, key, "s", &terms));
		g_variant_unref(view);
	}
	g_assert_nonnull(terms);
	g_assert_cmpstr(terms, !=, "");
	return terms;
}

/* adds what the market shows to the arguments of a purchase or a lease */
static void
add_terms(
	GVariantDict *dict,
	Realm        *realm,
	const gchar  *deed,
	gboolean      lease
){
	g_autofree gchar *terms = lease ? seen(realm, deed, "leases", "lease-terms") : seen(realm, deed, "sales", "terms");

	g_variant_dict_insert(dict, "terms", "s", terms);
}

static gboolean
has_notice(
	Realm       *realm,
	const gchar *text
){
	guint i;

	for (i = 0; i < realm->notices->len; i++)
		if (strstr(g_ptr_array_index(realm->notices, i), text) != NULL)
			return TRUE;
	return FALSE;
}

static gboolean
notice_arrived(gpointer data)
{
	gpointer *pair = (gpointer *)data;

	return has_notice((Realm *)pair[0], (const gchar *)pair[1]);
}

/* ------------------------------------------------------------------ */

/* claim, sell, buy over the wire, a retry after a lost answer, a guest */
static void
test_claim_and_sale(void)
{
	Realm realm;
	g_autoptr(LfOnlineEstate) alice = NULL;
	g_autoptr(LfOnlineEstate) bob = NULL;
	g_autoptr(LfOnlineEstate) guest = NULL;
	g_autoptr(GVariant) result = NULL;
	g_autoptr(GVariant) summary = NULL;
	g_autoptr(GVariant) deeds = NULL;
	g_autofree gchar *deed = NULL;
	GVariantDict dict;
	LfOnlineClient *client;
	gint64 price;
	guint64 buy;

	if (!realm_setup(&realm))
		goto out;
	alice = lf_online_estate_new(login(&realm, "alice", TRUE));
	bob = lf_online_estate_new(login(&realm, "bob", TRUE));
	grant(&realm, "alice", 20000);
	grant(&realm, "bob", 20000);

	/* the realm's price, then a claim at a stale price: refused, nothing paid */
	g_assert_cmpint(ask(&realm, alice, lf_online_estate_request(alice, LF_ONLINE_ESTATE_ACTION_APPRAISE,
	                                                       building_args(4097, -1, NULL)), &result),
	                ==, LF_ONLINE_ESTATE_STATUS_OK);
	g_assert_true(g_variant_lookup(result, "price", "x", &price));
	g_assert_true(g_variant_lookup(result, "deed", "s", &deed));
	g_assert_cmpstr(deed, ==, "b207-213-4097");
	g_assert_cmpint(price, >, 0);
	g_assert_cmpint(price, <, 20000);
	g_clear_pointer(&result, g_variant_unref);
	g_assert_cmpint(ask(&realm, alice, lf_online_estate_request(alice, LF_ONLINE_ESTATE_ACTION_CLAIM,
	                                                       building_args(4097, price - 1, NULL)), NULL),
	                ==, LF_ONLINE_ESTATE_STATUS_REFUSED);
	g_assert_cmpint(purse(&realm, "alice"), ==, 20000);
	g_assert_cmpint(lf_online_estate_get_purse(alice), ==, 20000);
	g_assert_cmpint(ask(&realm, alice, lf_online_estate_request(alice, LF_ONLINE_ESTATE_ACTION_CLAIM,
	                                                       building_args(4097, price, NULL)), NULL),
	                ==, LF_ONLINE_ESTATE_STATUS_OK);
	g_assert_cmpint(purse(&realm, "alice"), ==, 20000 - price);
	g_assert_cmpint(purse(&realm, LF_SERVER_ESTATE_TREASURY), ==, price);
	/* someone else's building */
	g_assert_cmpint(ask(&realm, bob, lf_online_estate_request(bob, LF_ONLINE_ESTATE_ACTION_CLAIM,
	                                                     building_args(4097, price, NULL)), NULL),
	                ==, LF_ONLINE_ESTATE_STATUS_EXISTS);
	g_assert_cmpint(purse(&realm, "bob"), ==, 20000);
	/* a temple is never for sale */
	{
		g_autoptr(GVariant) base = g_variant_ref_sink(building_args(9, price, NULL));

		g_variant_dict_init(&dict, base);
	}
	g_variant_dict_insert(&dict, "building-type", "i", (gint)LF_BUILDING_TYPE_TEMPLE);
	g_assert_cmpint(ask(&realm, bob, lf_online_estate_request(bob, LF_ONLINE_ESTATE_ACTION_CLAIM,
	                                                     g_variant_dict_end(&dict)), NULL),
	                ==, LF_ONLINE_ESTATE_STATUS_REFUSED);

	/* a sale to bob only; bob's wrong price is refused, the right one buys */
	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "deed", "s", deed);
	g_variant_dict_insert(&dict, "price", "x", (gint64)1000);
	g_variant_dict_insert(&dict, "buyer", "s", "bob");
	g_assert_cmpint(ask(&realm, alice, lf_online_estate_request(alice, LF_ONLINE_ESTATE_ACTION_SELL,
	                                                       g_variant_dict_end(&dict)), NULL),
	                ==, LF_ONLINE_ESTATE_STATUS_OK);
	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "deed", "s", deed);
	g_variant_dict_insert(&dict, "price", "x", (gint64)900);
	add_terms(&dict, &realm, deed, FALSE);
	g_assert_cmpint(ask(&realm, bob, lf_online_estate_request(bob, LF_ONLINE_ESTATE_ACTION_BUY,
	                                                     g_variant_dict_end(&dict)), NULL),
	                ==, LF_ONLINE_ESTATE_STATUS_REFUSED);
	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "deed", "s", deed);
	g_variant_dict_insert(&dict, "price", "x", (gint64)1000);
	add_terms(&dict, &realm, deed, FALSE);
	buy = lf_online_estate_request(bob, LF_ONLINE_ESTATE_ACTION_BUY, g_variant_dict_end(&dict));
	g_assert_cmpint(ask(&realm, bob, buy, NULL), ==, LF_ONLINE_ESTATE_STATUS_OK);
	/* the answer "was lost": the same intent again pays nothing more */
	g_assert_cmpint(ask(&realm, bob, lf_online_estate_retry(bob, buy), NULL), ==, LF_ONLINE_ESTATE_STATUS_OK);
	g_assert_cmpint(purse(&realm, "bob"), ==, 19000);
	/* alice: 1000 less the realm's 5 % */
	g_assert_cmpint(purse(&realm, "alice"), ==, 20000 - price + 950);
	g_assert_cmpint(purse(&realm, LF_SERVER_ESTATE_TREASURY), ==, price + 50);
	{
		gpointer pair[2] = { &realm, (gpointer)"sold Cottage by the gate" };

		g_assert_true(run_until(&realm, notice_arrived, pair, 5.0));
	}

	/* bob's summary lists the deed */
	g_assert_cmpint(ask(&realm, bob, lf_online_estate_request(bob, LF_ONLINE_ESTATE_ACTION_SUMMARY, NULL),
	                    &summary), ==, LF_ONLINE_ESTATE_STATUS_OK);
	deeds = g_variant_lookup_value(summary, "deeds", G_VARIANT_TYPE("aa{sv}"));
	g_assert_nonnull(deeds);
	g_assert_cmpuint(g_variant_n_children(deeds), ==, 1);
	{
		g_autoptr(GVariant) summary = lf_online_estate_get_summary(bob);

		g_assert_nonnull(summary);
	}

	/* a guest may look but not own */
	client = lf_online_client_new();
	g_ptr_array_add(realm.clients, client);
	g_assert_true(lf_online_client_set_trust_file(client, realm.cert, NULL));
	g_assert_true(lf_online_client_connect(client, "localhost", lf_server_get_port(realm.server),
	                                       LF_ONLINE_MODE_GUEST, "", "", "Visitor", NULL));
	g_assert_true(run_until(&realm, settled, client, 30.0));
	guest = lf_online_estate_new(client);
	g_assert_cmpint(ask(&realm, guest, lf_online_estate_request(guest, LF_ONLINE_ESTATE_ACTION_MARKET, NULL),
	                    NULL), ==, LF_ONLINE_ESTATE_STATUS_OK);
	g_assert_cmpint(ask(&realm, guest, lf_online_estate_request(guest, LF_ONLINE_ESTATE_ACTION_CLAIM,
	                                                       building_args(77, price, NULL)), NULL),
	                ==, LF_ONLINE_ESTATE_STATUS_UNAVAILABLE);

	/* bad arguments are answered, never acted on */
	g_assert_cmpint(ask(&realm, bob, lf_online_estate_request(bob, LF_ONLINE_ESTATE_ACTION_SELL, NULL), NULL),
	                ==, LF_ONLINE_ESTATE_STATUS_INVALID);
	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "deed", "s", "no such deed");
	g_assert_cmpint(ask(&realm, bob, lf_online_estate_request(bob, LF_ONLINE_ESTATE_ACTION_CANCEL_SALE,
	                                                     g_variant_dict_end(&dict)), NULL),
	                ==, LF_ONLINE_ESTATE_STATUS_INVALID);
	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "deed", "s", "b1-1-1");
	g_assert_cmpint(ask(&realm, bob, lf_online_estate_request(bob, LF_ONLINE_ESTATE_ACTION_CANCEL_SALE,
	                                                     g_variant_dict_end(&dict)), NULL),
	                ==, LF_ONLINE_ESTATE_STATUS_NOT_FOUND);
out:
	realm_teardown(&realm);
}

/* the arguments of a purchase, a sale or a lease of @deed for @coins */
static GVariant *
deal(
	const gchar *deed,
	const gchar *what,
	gint64       coins,
	const gchar *terms,
	const gchar *intent
){
	GVariantDict dict;

	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "deed", "s", deed);
	g_variant_dict_insert(&dict, what, "x", coins);
	if (terms != NULL)
		g_variant_dict_insert(&dict, "terms", "s", terms);
	g_variant_dict_insert(&dict, "intent", "s", intent);
	return g_variant_dict_end(&dict);
}

static GVariant *
lease_offer(
	const gchar *deed,
	const gchar *tenant,
	gint64       rent,
	gint64       deposit,
	guint32      periods
){
	GVariantDict dict;

	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "deed", "s", deed);
	g_variant_dict_insert(&dict, "rent", "x", rent);
	g_variant_dict_insert(&dict, "deposit", "x", deposit);
	g_variant_dict_insert(&dict, "periods", "u", periods);
	if (tenant != NULL)
		g_variant_dict_insert(&dict, "tenant", "s", tenant);
	return g_variant_dict_end(&dict);
}

/* a player gets the deal its window showed, or none: the seller lets the
 * house to a friend at the same price, the owner asks a higher deposit at
 * the same rent */
static void
test_as_seen(void)
{
	Realm realm;
	g_autofree gchar *deed = NULL;
	g_autofree gchar *shown = NULL;
	g_autofree gchar *leased = NULL;
	g_autofree gchar *flat = NULL;
	g_autofree gchar *offer = NULL;
	g_autofree gchar *dear = NULL;
	gint64 friend;

	if (!realm_setup(&realm))
		goto out;
	grant(&realm, "olga", 50000);
	grant(&realm, "fred", 100);
	grant(&realm, "bob", 1000);
	deed = claim(&realm, "olga", 12);
	flat = claim(&realm, "olga", 13);

	g_assert_cmpint(call(&realm, "olga", LF_ONLINE_ESTATE_ACTION_SELL, deal(deed, "price", 600, NULL, "s1"), NULL),
	                ==, LF_ONLINE_ESTATE_STATUS_OK);
	shown = seen(&realm, deed, "sales", "terms");
	/* a client that does not say what it saw buys nothing */
	g_assert_cmpint(call(&realm, "bob", LF_ONLINE_ESTATE_ACTION_BUY, deal(deed, "price", 600, NULL, "b0"), NULL),
	                ==, LF_ONLINE_ESTATE_STATUS_INVALID);
	g_assert_cmpint(call(&realm, "olga", LF_ONLINE_ESTATE_ACTION_CANCEL_SALE, deal(deed, "price", 0, NULL, "c1"),
	                     NULL), ==, LF_ONLINE_ESTATE_STATUS_OK);
	g_assert_cmpint(call(&realm, "olga", LF_ONLINE_ESTATE_ACTION_OFFER_LEASE, lease_offer(deed, "fred", 1, 0, 520),
	                     NULL), ==, LF_ONLINE_ESTATE_STATUS_OK);
	{
		g_autofree gchar *terms = seen(&realm, deed, "leases", "lease-terms");

		g_assert_cmpint(call(&realm, "fred", LF_ONLINE_ESTATE_ACTION_TAKE_LEASE,
		                     deal(deed, "rent", 1, terms, "l1"), NULL), ==, LF_ONLINE_ESTATE_STATUS_OK);
	}
	friend = purse(&realm, "fred");
	g_assert_cmpint(friend, ==, 99);
	g_assert_cmpint(call(&realm, "olga", LF_ONLINE_ESTATE_ACTION_SELL, deal(deed, "price", 600, NULL, "s2"), NULL),
	                ==, LF_ONLINE_ESTATE_STATUS_OK);
	g_assert_cmpint(call(&realm, "bob", LF_ONLINE_ESTATE_ACTION_BUY, deal(deed, "price", 600, shown, "b1"), NULL),
	                ==, LF_ONLINE_ESTATE_STATUS_REFUSED);
	g_assert_cmpint(purse(&realm, "bob"), ==, 1000);
	/* shown the tenant, bob may still want it; a retry pays nothing more */
	leased = seen(&realm, deed, "sales", "terms");
	g_assert_cmpint(call(&realm, "bob", LF_ONLINE_ESTATE_ACTION_BUY, deal(deed, "price", 600, leased, "b2"), NULL),
	                ==, LF_ONLINE_ESTATE_STATUS_OK);
	g_assert_cmpint(call(&realm, "bob", LF_ONLINE_ESTATE_ACTION_BUY, deal(deed, "price", 600, leased, "b2"), NULL),
	                ==, LF_ONLINE_ESTATE_STATUS_OK);
	g_assert_cmpint(purse(&realm, "bob"), ==, 400);

	/* the same rent with another deposit */
	g_assert_cmpint(call(&realm, "olga", LF_ONLINE_ESTATE_ACTION_OFFER_LEASE, lease_offer(flat, NULL, 10, 5, 4),
	                     NULL), ==, LF_ONLINE_ESTATE_STATUS_OK);
	offer = seen(&realm, flat, "leases", "lease-terms");
	g_assert_cmpint(call(&realm, "olga", LF_ONLINE_ESTATE_ACTION_OFFER_LEASE, lease_offer(flat, NULL, 10, 300, 4),
	                     NULL), ==, LF_ONLINE_ESTATE_STATUS_OK);
	g_assert_cmpint(call(&realm, "bob", LF_ONLINE_ESTATE_ACTION_TAKE_LEASE, deal(flat, "rent", 10, NULL, "t0"), NULL),
	                ==, LF_ONLINE_ESTATE_STATUS_INVALID);
	g_assert_cmpint(call(&realm, "bob", LF_ONLINE_ESTATE_ACTION_TAKE_LEASE, deal(flat, "rent", 10, offer, "t1"), NULL),
	                ==, LF_ONLINE_ESTATE_STATUS_REFUSED);
	g_assert_cmpint(purse(&realm, "bob"), ==, 400);
	dear = seen(&realm, flat, "leases", "lease-terms");
	g_assert_cmpint(call(&realm, "bob", LF_ONLINE_ESTATE_ACTION_TAKE_LEASE, deal(flat, "rent", 10, dear, "t2"), NULL),
	                ==, LF_ONLINE_ESTATE_STATUS_OK);
	g_assert_cmpint(purse(&realm, "bob"), ==, 90);
out:
	realm_teardown(&realm);
}

/* two buyers at the same moment: one deed, one payment */
static void
test_race(void)
{
	Realm realm;
	g_autoptr(LfOnlineEstate) bob = NULL;
	g_autoptr(LfOnlineEstate) carol = NULL;
	g_autofree gchar *deed = NULL;
	GVariantDict dict;
	LfOnlineEstateStatus first;
	LfOnlineEstateStatus second;
	guint64 a;
	guint64 b;

	if (!realm_setup(&realm))
		goto out;
	bob = lf_online_estate_new(login(&realm, "bob", TRUE));
	carol = lf_online_estate_new(login(&realm, "carol", TRUE));
	grant(&realm, "olga", 50000);
	grant(&realm, "bob", 700);
	grant(&realm, "carol", 700);
	deed = claim(&realm, "olga", 12);
	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "deed", "s", deed);
	g_variant_dict_insert(&dict, "price", "x", (gint64)600);
	g_assert_cmpint(call(&realm, "olga", LF_ONLINE_ESTATE_ACTION_SELL, g_variant_dict_end(&dict), NULL),
	                ==, LF_ONLINE_ESTATE_STATUS_OK);

	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "deed", "s", deed);
	g_variant_dict_insert(&dict, "price", "x", (gint64)600);
	add_terms(&dict, &realm, deed, FALSE);
	a = lf_online_estate_request(bob, LF_ONLINE_ESTATE_ACTION_BUY, g_variant_dict_end(&dict));
	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "deed", "s", deed);
	g_variant_dict_insert(&dict, "price", "x", (gint64)600);
	add_terms(&dict, &realm, deed, FALSE);
	b = lf_online_estate_request(carol, LF_ONLINE_ESTATE_ACTION_BUY, g_variant_dict_end(&dict));
	first = ask(&realm, bob, a, NULL);
	second = ask(&realm, carol, b, NULL);
	g_assert_true((first == LF_ONLINE_ESTATE_STATUS_OK) != (second == LF_ONLINE_ESTATE_STATUS_OK));
	g_assert_cmpint(purse(&realm, "bob") + purse(&realm, "carol"), ==, 800);
out:
	realm_teardown(&realm);
}

/* rent while everyone is offline; the owner told at its next log-in */
static void
test_lease_offline(void)
{
	Realm realm;
	g_autoptr(GVariant) result = NULL;
	g_autoptr(GVariant) section = NULL;
	g_autoptr(GVariant) inbox = NULL;
	g_autofree gchar *deed = NULL;
	GVariantDict dict;
	LfOnlineClient *client;
	gpointer pair[2];
	gint64 olga;
	gint64 tom;
	gint64 earned;

	if (!realm_setup(&realm))
		goto out;
	/* records for both accounts: a first log-in and out */
	logout(&realm, login(&realm, "olga", TRUE));
	logout(&realm, login(&realm, "tom", TRUE));
	grant(&realm, "olga", 50000);
	grant(&realm, "tom", 100);
	deed = claim(&realm, "olga", 30);
	olga = purse(&realm, "olga");

	/* a week's rent of 20, a deposit of 15, four weeks */
	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "deed", "s", deed);
	g_variant_dict_insert(&dict, "rent", "x", (gint64)20);
	g_variant_dict_insert(&dict, "deposit", "x", (gint64)15);
	g_variant_dict_insert(&dict, "periods", "u", 6u);
	g_assert_cmpint(call(&realm, "olga", LF_ONLINE_ESTATE_ACTION_OFFER_LEASE, g_variant_dict_end(&dict), NULL),
	                ==, LF_ONLINE_ESTATE_STATUS_OK);
	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "deed", "s", deed);
	g_variant_dict_insert(&dict, "rent", "x", (gint64)20);
	g_variant_dict_insert(&dict, "intent", "s", "lease-1");
	add_terms(&dict, &realm, deed, TRUE);
	g_assert_cmpint(call(&realm, "tom", LF_ONLINE_ESTATE_ACTION_TAKE_LEASE, g_variant_dict_end(&dict), NULL),
	                ==, LF_ONLINE_ESTATE_STATUS_OK);
	tom = purse(&realm, "tom");
	g_assert_cmpint(tom, ==, 65);
	(void)earned;
	g_assert_cmpint(purse(&realm, "olga"), ==, olga + 20);

	/* two weeks pass with nobody online: the sweep collects */
	lf_server_estate_set_clock(estate_of(&realm), T0 + 2 * WEEK + 10);
	lf_server_estate_sweep(estate_of(&realm));
	g_assert_cmpint(purse(&realm, "tom"), ==, 25);
	g_assert_cmpint(purse(&realm, "olga"), ==, olga + 60);
	section = lf_server_store_load_account_section(lf_server_get_store(realm.server), "olga", "estate", NULL);
	g_assert_nonnull(section);
	inbox = g_variant_lookup_value(section, "inbox", G_VARIANT_TYPE("a(sx)"));
	g_assert_cmpuint(g_variant_n_children(inbox), ==, 1);

	/* olga logs in: told, the inbox emptied */
	client = login(&realm, "olga", FALSE);
	pair[0] = &realm;
	pair[1] = (gpointer)"While you were away";
	g_assert_true(run_until(&realm, notice_arrived, pair, 5.0));
	g_assert_true(has_notice(&realm, "rent of Cottage by the gate 40"));
	g_clear_pointer(&inbox, g_variant_unref);
	g_clear_pointer(&section, g_variant_unref);
	section = lf_server_store_load_account_section(lf_server_get_store(realm.server), "olga", "estate", NULL);
	inbox = g_variant_lookup_value(section, "inbox", G_VARIANT_TYPE("a(sx)"));
	g_assert_cmpuint(g_variant_n_children(inbox), ==, 0);
	logout(&realm, client);

	/* a third week paid in full */
	lf_server_estate_set_clock(estate_of(&realm), T0 + 3 * WEEK + 20);
	lf_server_estate_sweep(estate_of(&realm));
	g_assert_cmpint(purse(&realm, "tom"), ==, 5);
	g_assert_cmpint(purse(&realm, "olga"), ==, olga + 80);
	/* then tom's purse runs dry: a short week (5 of 20), and the next
	 * unpaid one ends the lease; the deposit (15) pays what it can of the
	 * 35 owed */
	lf_server_estate_set_clock(estate_of(&realm), T0 + 5 * WEEK + 30);
	lf_server_estate_sweep(estate_of(&realm));
	g_assert_cmpint(purse(&realm, "tom"), ==, 0);
	g_assert_cmpint(purse(&realm, "olga"), ==, olga + 100);
	g_assert_cmpint(call(&realm, "olga", LF_ONLINE_ESTATE_ACTION_SUMMARY, NULL, &result), ==,
	                LF_ONLINE_ESTATE_STATUS_OK);
	{
		g_autoptr(GVariant) deeds = NULL;
		g_autoptr(GVariant) first = NULL;
		const gchar *lease;

		deeds = g_variant_lookup_value(result, "deeds", G_VARIANT_TYPE("aa{sv}"));
		g_assert_cmpuint(g_variant_n_children(deeds), ==, 1);
		first = g_variant_get_child_value(deeds, 0);
		g_assert_true(g_variant_lookup(first, "lease", "&s", &lease));
		g_assert_cmpstr(lease, ==, "none");
	}
out:
	realm_teardown(&realm);
}

static gint64
business_earned(
	Realm       *realm,
	const gchar *deed
){
	g_autoptr(GVariant) record = NULL;
	gint64 earned;

	record = lf_server_store_load_business(lf_server_get_store(realm->server), deed, NULL);
	g_assert_nonnull(record);
	g_assert_true(g_variant_lookup(record, "earned", "x", &earned));
	return earned;
}

/* a shop with staff, its weeks run while its owner is away, an investor's
 * dividends, and a restart that repeats a week without paying twice */
static void
test_business(void)
{
	Realm realm;
	g_autoptr(GVariant) result = NULL;
	g_autoptr(GVariant) record = NULL;
	g_autoptr(GVariant) before = NULL;
	g_autofree gchar *deed = NULL;
	g_autofree gchar *venture = NULL;
	GVariantDict dict;
	gint64 mia;
	gint64 ann;
	gint64 earned;
	guint64 week;
	guint i;

	if (!realm_setup(&realm))
		goto out;
	grant(&realm, "mia", 100000);
	grant(&realm, "ann", 1000);
	deed = claim(&realm, "mia", 40);

	/* nobody else opens a business in mia's building */
	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "deed", "s", deed);
	g_variant_dict_insert(&dict, "kind", "s", "shop");
	g_assert_cmpint(call(&realm, "ann", LF_ONLINE_ESTATE_ACTION_OPEN_BUSINESS, g_variant_dict_end(&dict), NULL),
	                ==, LF_ONLINE_ESTATE_STATUS_REFUSED);
	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "deed", "s", deed);
	g_variant_dict_insert(&dict, "kind", "s", "nonsense");
	g_assert_cmpint(call(&realm, "mia", LF_ONLINE_ESTATE_ACTION_OPEN_BUSINESS, g_variant_dict_end(&dict), NULL),
	                ==, LF_ONLINE_ESTATE_STATUS_INVALID);
	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "deed", "s", deed);
	g_variant_dict_insert(&dict, "kind", "s", "shop");
	g_variant_dict_insert(&dict, "name", "s", "Mia's Sundries");
	g_assert_cmpint(call(&realm, "mia", LF_ONLINE_ESTATE_ACTION_OPEN_BUSINESS, g_variant_dict_end(&dict), NULL),
	                ==, LF_ONLINE_ESTATE_STATUS_OK);
	g_assert_cmpuint(lf_server_estate_get_business_count(estate_of(&realm)), ==, 1);
	for (i = 0; i < 2; i++) {
		g_variant_dict_init(&dict, NULL);
		g_variant_dict_insert(&dict, "deed", "s", deed);
		g_variant_dict_insert(&dict, "role", "s", "clerk");
		g_assert_cmpint(call(&realm, "mia", LF_ONLINE_ESTATE_ACTION_HIRE, g_variant_dict_end(&dict), NULL),
		                ==, LF_ONLINE_ESTATE_STATUS_OK);
	}
	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "deed", "s", deed);
	g_variant_dict_insert(&dict, "restock-target", "i", 200);
	g_variant_dict_insert(&dict, "payout", "u", 50u);
	g_variant_dict_insert(&dict, "price-level", "i", 110);
	g_assert_cmpint(call(&realm, "mia", LF_ONLINE_ESTATE_ACTION_SET_BUSINESS, g_variant_dict_end(&dict), NULL),
	                ==, LF_ONLINE_ESTATE_STATUS_OK);
	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "deed", "s", deed);
	g_variant_dict_insert(&dict, "price-level", "i", 500);
	g_assert_cmpint(call(&realm, "mia", LF_ONLINE_ESTATE_ACTION_SET_BUSINESS, g_variant_dict_end(&dict), NULL),
	                ==, LF_ONLINE_ESTATE_STATUS_INVALID);

	/* shares: ann buys 10 of 100 at 20 */
	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "deed", "s", deed);
	g_variant_dict_insert(&dict, "unit-price", "x", (gint64)20);
	g_variant_dict_insert(&dict, "units", "u", 100u);
	g_assert_cmpint(call(&realm, "mia", LF_ONLINE_ESTATE_ACTION_OPEN_VENTURE, g_variant_dict_end(&dict), &result),
	                ==, LF_ONLINE_ESTATE_STATUS_OK);
	g_assert_true(g_variant_lookup(result, "venture", "s", &venture));
	g_clear_pointer(&result, g_variant_unref);
	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "venture", "s", venture);
	g_variant_dict_insert(&dict, "units", "u", 10u);
	g_variant_dict_insert(&dict, "intent", "s", "shares-1");
	g_assert_cmpint(call(&realm, "ann", LF_ONLINE_ESTATE_ACTION_INVEST, g_variant_dict_end(&dict), NULL),
	                ==, LF_ONLINE_ESTATE_STATUS_OK);
	g_assert_cmpint(purse(&realm, "ann"), ==, 800);

	/* three weeks pass: the sweep runs them, paying mia and ann */
	mia = purse(&realm, "mia");
	ann = purse(&realm, "ann");
	lf_server_estate_set_clock(estate_of(&realm), T0 + 4 * WEEK + 1);
	lf_server_estate_sweep(estate_of(&realm));
	/* the record as it stands before the next week: a crash after that
	 * week's payments but before its record is written leaves this */
	before = lf_server_store_load_business(lf_server_get_store(realm.server), deed, NULL);
	g_assert_nonnull(before);
	lf_server_estate_set_clock(estate_of(&realm), T0 + 5 * WEEK + 1);
	lf_server_estate_sweep(estate_of(&realm));
	record = lf_server_store_load_business(lf_server_get_store(realm.server), deed, NULL);
	g_assert_nonnull(record);
	g_assert_true(g_variant_lookup(record, "week", "t", &week));
	g_assert_cmpuint(week, ==, lf_server_estate_get_week(estate_of(&realm)));
	earned = business_earned(&realm, deed);
	{
		guint32 weeks;
		g_autoptr(GVariant) last = NULL;
		gint32 customers;
		gint32 sales;
		gint32 revenue;

		g_assert_true(g_variant_lookup(record, "weeks", "u", &weeks));
		g_assert_cmpuint(weeks, ==, 4);
		last = g_variant_lookup_value(record, "last", G_VARIANT_TYPE("(uiiiiiiis)"));
		g_variant_get(last, "(uiiiiiii&s)", NULL, &customers, &sales, &revenue, NULL, NULL, NULL, NULL, NULL);
		g_test_message("4 weeks: earned %" G_GINT64_FORMAT ", last week %d customers, %d sales, %d revenue; "
		               "ann +%" G_GINT64_FORMAT, earned, customers, sales, revenue, purse(&realm, "ann") - ann);
		/* a stocked shop with two clerks in a city sells */
		g_assert_cmpint(customers, >, 0);
		g_assert_cmpint(sales, >, 0);
	}
	/* whatever the weeks made went to mia and her shareholder, all of it */
	if (earned > 0)
		g_assert_cmpint(purse(&realm, "ann"), >, ann);
	g_assert_cmpint(purse(&realm, "ann") - ann + purse(&realm, "mia") - mia + purse(&realm, LF_SERVER_ESTATE_TREASURY),
	                >=, earned);

	/* the crash: the record goes back to before the last week; after a
	 * restart the week runs again from the same state and pays nothing */
	g_assert_true(lf_server_store_save_business(lf_server_get_store(realm.server), deed,
	                                            before, NULL));
	mia = purse(&realm, "mia");
	ann = purse(&realm, "ann");
	stop_server(&realm);
	start_server(&realm);
	g_assert_cmpuint(lf_server_estate_get_business_count(estate_of(&realm)), ==, 1);
	lf_server_estate_set_clock(estate_of(&realm), T0 + 5 * WEEK + 2);
	lf_server_estate_sweep(estate_of(&realm));
	g_assert_cmpint(purse(&realm, "ann"), ==, ann);
	g_assert_cmpint(purse(&realm, "mia"), ==, mia);
	g_clear_pointer(&record, g_variant_unref);
	record = lf_server_store_load_business(lf_server_get_store(realm.server), deed, NULL);
	g_assert_true(g_variant_lookup(record, "week", "t", &week));
	g_assert_cmpuint(week, ==, lf_server_estate_get_week(estate_of(&realm)));

	/* the building sold: the business closes at its next week */
	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "deed", "s", deed);
	g_variant_dict_insert(&dict, "price", "x", (gint64)100);
	g_assert_cmpint(call(&realm, "mia", LF_ONLINE_ESTATE_ACTION_SELL, g_variant_dict_end(&dict), NULL),
	                ==, LF_ONLINE_ESTATE_STATUS_OK);
	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "deed", "s", deed);
	g_variant_dict_insert(&dict, "price", "x", (gint64)100);
	g_variant_dict_insert(&dict, "intent", "s", "buy-shop");
	add_terms(&dict, &realm, deed, FALSE);
	g_assert_cmpint(call(&realm, "ann", LF_ONLINE_ESTATE_ACTION_BUY, g_variant_dict_end(&dict), NULL),
	                ==, LF_ONLINE_ESTATE_STATUS_OK);
	lf_server_estate_set_clock(estate_of(&realm), T0 + 6 * WEEK + 3);
	lf_server_estate_sweep(estate_of(&realm));
	g_assert_cmpuint(lf_server_estate_get_business_count(estate_of(&realm)), ==, 0);
out:
	realm_teardown(&realm);
}

typedef struct {
	Realm       *realm;
	const gchar *room;
	guint        objects;
} RoomObjects;

static gboolean
room_has_objects(gpointer data)
{
	RoomObjects *r;
	LfServerRoom *room;

	r = (RoomObjects *)data;
	room = lf_server_get_room(r->realm->server, r->room);
	return room != NULL && lf_server_room_get_object_count(room) == r->objects;
}

static gboolean
in_room(gpointer data)
{
	gpointer *pair = (gpointer *)data;

	return g_strcmp0(lf_server_get_player_room(((Realm *)pair[0])->server, (const gchar *)pair[1]),
	                 "exterior:207,213") == 0;
}

static GVariant *
wagon_args(
	guint32 wagon,
	gdouble x
){
	GVariantDict dict;

	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "wagon", "u", wagon);
	g_variant_dict_insert(&dict, "kind", "s", "wagon");
	g_variant_dict_insert(&dict, "x", "d", x);
	g_variant_dict_insert(&dict, "y", "d", 0.0);
	g_variant_dict_insert(&dict, "z", "d", 10.0);
	return g_variant_dict_end(&dict);
}

/* G2: whether alice's client sees @count people of the realm */
typedef struct {
	Realm          *realm;
	LfOnlineClient *client;
	guint           count;
} PeopleSeen;

static gboolean
client_sees_people(gpointer data)
{
	g_autoptr(GArray) ids = NULL;
	PeopleSeen *p;
	guint n;
	guint i;

	p = (PeopleSeen *)data;
	ids = lf_online_client_list_entities(p->client);
	n = 0;
	for (i = 0; i < ids->len; i++) {
		LfOnlineEntityKind kind;
		guint32 flags;

		if (lf_online_client_get_entity(p->client, g_array_index(ids, guint64, i), &kind, NULL, NULL, NULL,
		                                &flags) &&
		    kind == LF_ONLINE_ENTITY_NPC && lf_staff_npc_look_role(flags) == LF_STAFF_ROLE_CLERK)
			n++;
	}
	return n == p->count;
}

static gboolean
staff_shown(gpointer data)
{
	PeopleSeen *p;

	p = (PeopleSeen *)data;
	return lf_server_estate_get_staff_shown(estate_of(p->realm), "interior:207,213:0,0:41") == p->count;
}

static void
test_business_staff(void)
{
	Realm realm;
	LfOnlineClient *mia;
	g_autofree gchar *deed = NULL;
	GVariantDict dict;
	PeopleSeen seen;
	guint i;

	if (!realm_setup(&realm))
		goto out;
	mia = login(&realm, "mia", TRUE);
	grant(&realm, "mia", 100000);
	deed = claim(&realm, "mia", 41);
	g_assert_cmpstr(deed, ==, "b207-213-41");
	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "deed", "s", deed);
	g_variant_dict_insert(&dict, "kind", "s", "shop");
	g_assert_cmpint(call(&realm, "mia", LF_ONLINE_ESTATE_ACTION_OPEN_BUSINESS, g_variant_dict_end(&dict), NULL),
	                ==, LF_ONLINE_ESTATE_STATUS_OK);
	for (i = 0; i < 2; i++) {
		g_variant_dict_init(&dict, NULL);
		g_variant_dict_insert(&dict, "deed", "s", deed);
		g_variant_dict_insert(&dict, "role", "s", "clerk");
		g_assert_cmpint(call(&realm, "mia", LF_ONLINE_ESTATE_ACTION_HIRE, g_variant_dict_end(&dict), NULL),
		                ==, LF_ONLINE_ESTATE_STATUS_OK);
	}
	/* nobody in the building: nobody stands there */
	seen.realm = &realm;
	seen.client = mia;
	seen.count = 0;
	lf_server_estate_sweep(estate_of(&realm));
	g_assert_true(staff_shown(&seen));

	/* mia walks in: both clerks stand there, and her client sees them */
	g_assert_true(lf_online_client_enter(mia, "interior:207,213:0,0:41", 2.0, 0.0, 2.0, 0.0));
	seen.count = 2;
	g_assert_true(run_until(&realm, staff_shown, &seen, 5.0));
	g_assert_true(run_until(&realm, client_sees_people, &seen, 5.0));

	/* she leaves: they go */
	g_assert_true(lf_online_client_enter(mia, "exterior:207,213", 10.0, 0.0, 10.0, 0.0));
	seen.count = 0;
	g_assert_true(run_until(&realm, staff_shown, &seen, 5.0));
out:
	realm_teardown(&realm);
}

/* the warden: parking, showing, keys, towing */
static void
test_warden(void)
{
	Realm realm;
	LfOnlineClient *alice;
	LfOnlineClient *bob;
	g_autoptr(GVariant) result = NULL;
	GVariantDict dict;
	RoomObjects objects;
	gpointer pair[2];

	if (!realm_setup(&realm))
		goto out;
	alice = login(&realm, "alice", TRUE);
	bob = login(&realm, "bob", TRUE);
	grant(&realm, "alice", 200);
	g_assert_true(lf_online_client_enter(alice, "exterior:207,213", 10.0, 0.0, 10.0, 0.0));
	g_assert_true(lf_online_client_enter(bob, "exterior:207,213", 14.0, 0.0, 10.0, 0.0));
	pair[0] = &realm;
	pair[1] = (gpointer)"alice";
	g_assert_true(run_until(&realm, in_room, pair, 5.0));
	pair[1] = (gpointer)"bob";
	g_assert_true(run_until(&realm, in_room, pair, 5.0));

	/* the wagon must stand beside the player */
	g_assert_cmpint(call(&realm, "alice", LF_ONLINE_ESTATE_ACTION_PARK_WAGON, wagon_args(1, 500.0), NULL),
	                ==, LF_ONLINE_ESTATE_STATUS_REFUSED);
	g_assert_cmpint(call(&realm, "alice", LF_ONLINE_ESTATE_ACTION_PARK_WAGON, wagon_args(1, 12.0), NULL),
	                ==, LF_ONLINE_ESTATE_STATUS_OK);
	g_assert_cmpuint(lf_server_estate_get_wagon_count(estate_of(&realm)), ==, 1);
	/* shown in the room while players are there */
	objects.realm = &realm;
	objects.room = "exterior:207,213";
	objects.objects = 1;
	g_assert_true(run_until(&realm, room_has_objects, &objects, 5.0));

	/* bob is turned away; with a key and close enough he may open it */
	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "owner", "s", "alice");
	g_variant_dict_insert(&dict, "wagon", "u", 1u);
	g_assert_cmpint(call(&realm, "bob", LF_ONLINE_ESTATE_ACTION_OPEN_WAGON, g_variant_dict_end(&dict), NULL),
	                ==, LF_ONLINE_ESTATE_STATUS_REFUSED);
	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "wagon", "u", 1u);
	g_variant_dict_insert(&dict, "account", "s", "bob");
	g_assert_cmpint(call(&realm, "alice", LF_ONLINE_ESTATE_ACTION_WAGON_KEY, g_variant_dict_end(&dict), NULL),
	                ==, LF_ONLINE_ESTATE_STATUS_OK);
	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "owner", "s", "alice");
	g_variant_dict_insert(&dict, "wagon", "u", 1u);
	g_assert_cmpint(call(&realm, "bob", LF_ONLINE_ESTATE_ACTION_OPEN_WAGON, g_variant_dict_end(&dict), &result),
	                ==, LF_ONLINE_ESTATE_STATUS_OK);
	g_clear_pointer(&result, g_variant_unref);
	/* nobody parks a fourth wagon */
	g_assert_cmpint(call(&realm, "alice", LF_ONLINE_ESTATE_ACTION_PARK_WAGON, wagon_args(2, 12.0), NULL),
	                ==, LF_ONLINE_ESTATE_STATUS_OK);
	g_assert_cmpint(call(&realm, "alice", LF_ONLINE_ESTATE_ACTION_PARK_WAGON, wagon_args(3, 12.0), NULL),
	                ==, LF_ONLINE_ESTATE_STATUS_OK);
	g_assert_cmpint(call(&realm, "alice", LF_ONLINE_ESTATE_ACTION_PARK_WAGON, wagon_args(4, 12.0), NULL),
	                ==, LF_ONLINE_ESTATE_STATUS_NO_FUNDS);
	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "wagon", "u", 3u);
	g_assert_cmpint(call(&realm, "alice", LF_ONLINE_ESTATE_ACTION_UNPARK_WAGON, g_variant_dict_end(&dict), NULL),
	                ==, LF_ONLINE_ESTATE_STATUS_OK);

	/* three days later the warden tows; the room no longer shows them */
	lf_server_estate_set_clock(estate_of(&realm), T0 + 73 * 3600);
	lf_server_estate_sweep(estate_of(&realm));
	objects.objects = 0;
	g_assert_true(run_until(&realm, room_has_objects, &objects, 5.0));
	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "owner", "s", "alice");
	g_variant_dict_insert(&dict, "wagon", "u", 1u);
	g_assert_cmpint(call(&realm, "bob", LF_ONLINE_ESTATE_ACTION_OPEN_WAGON, g_variant_dict_end(&dict), NULL),
	                ==, LF_ONLINE_ESTATE_STATUS_REFUSED);
	/* the fee takes it back, once */
	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "wagon", "u", 1u);
	g_variant_dict_insert(&dict, "intent", "s", "yard-1");
	g_assert_cmpint(call(&realm, "alice", LF_ONLINE_ESTATE_ACTION_RETRIEVE_WAGON, g_variant_dict_end(&dict), NULL),
	                ==, LF_ONLINE_ESTATE_STATUS_OK);
	g_assert_cmpint(purse(&realm, "alice"), ==, 150);
	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "wagon", "u", 1u);
	g_variant_dict_insert(&dict, "intent", "s", "yard-1");
	/* a retry is answered again (the cargo handed back), never charged twice */
	g_assert_cmpint(call(&realm, "alice", LF_ONLINE_ESTATE_ACTION_RETRIEVE_WAGON, g_variant_dict_end(&dict), NULL),
	                ==, LF_ONLINE_ESTATE_STATUS_OK);
	g_assert_cmpint(purse(&realm, "alice"), ==, 150);
	/* the second wagon back the same way */
	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "wagon", "u", 2u);
	g_variant_dict_insert(&dict, "intent", "s", "yard-2");
	g_assert_cmpint(call(&realm, "alice", LF_ONLINE_ESTATE_ACTION_RETRIEVE_WAGON, g_variant_dict_end(&dict), NULL),
	                ==, LF_ONLINE_ESTATE_STATUS_OK);
	g_assert_cmpint(purse(&realm, "alice"), ==, 100);

	/* the warden's record survives a restart */
	stop_server(&realm);
	start_server(&realm);
	g_assert_cmpuint(lf_server_estate_get_wagon_count(estate_of(&realm)), ==, 0);
	(void)bob;
out:
	realm_teardown(&realm);
}

/* a Steel Longsword's state, as the market's fixtures hold it */
#define SWORD_STATE "{'uid': <uint64 9>, 'template': <int32 12>, 'group': <int32 3>, 'group-index': <int32 5>, 'material': <int32 2>, 'condition': <int32 900>, 'max-condition': <int32 1000>, 'stack': <int32 1>, 'dye': <int32 0>, 'variant': <int32 0>, 'message': <int32 0>, 'value': <int32 120>, 'weight': <0.5>, 'archive': <int32 0>, 'record': <int32 0>, 'enchantments': <@a(ii) []>}"

static GVariant *
load_args(
	guint32      wagon,
	const gchar *intent,
	const gchar *state
){
	g_autoptr(GError) error = NULL;
	GVariantDict dict;
	g_autoptr(GVariant) parsed = NULL;

	parsed = g_variant_parse(G_VARIANT_TYPE_VARDICT, state, NULL, NULL, &error);
	g_assert_no_error(error);
	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "wagon", "u", wagon);
	g_variant_dict_insert_value(&dict, "item", parsed);
	g_variant_dict_insert(&dict, "name", "s", "Steel Longsword");
	g_variant_dict_insert(&dict, "slot", "s", "right-hand");
	g_variant_dict_insert(&dict, "intent", "s", intent);
	return g_variant_dict_end(&dict);
}

static GVariant *
take_args(
	const gchar *owner,
	guint32      wagon,
	guint64      cargo,
	const gchar *intent
){
	GVariantDict dict;

	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "owner", "s", owner);
	g_variant_dict_insert(&dict, "wagon", "u", wagon);
	g_variant_dict_insert(&dict, "cargo", "t", cargo);
	g_variant_dict_insert(&dict, "intent", "s", intent);
	return g_variant_dict_end(&dict);
}

/* the number of items a wagon's view holds */
static guint
cargo_count(GVariant *result)
{
	g_autoptr(GVariant) view = NULL;
	g_autoptr(GVariant) cargo = NULL;

	view = g_variant_lookup_value(result, "wagon", G_VARIANT_TYPE_VARDICT);
	g_assert_nonnull(view);
	cargo = g_variant_lookup_value(view, "cargo", G_VARIANT_TYPE("aa{sv}"));
	g_assert_nonnull(cargo);
	return (guint)g_variant_n_children(cargo);
}

static void
enter_town(
	Realm          *realm,
	LfOnlineClient *client,
	const gchar    *account,
	gdouble         x
){
	gpointer pair[2];

	g_assert_true(lf_online_client_enter(client, "exterior:207,213", x, 0.0, 10.0, 0.0));
	pair[0] = realm;
	pair[1] = (gpointer)account;
	g_assert_true(run_until(realm, in_room, pair, 5.0));
}

/* the M18 integration: a wagon's cargo held by the realm: loaded once
 * per intent through the item authority, opened by the owner or a key
 * holder, taken once (a retry answered with the same item), handed back
 * when the wagon leaves, kept across a restart */
static void
test_cargo(void)
{
	Realm realm;
	LfOnlineClient *alice;
	LfOnlineClient *bob;
	g_autoptr(GVariant) result = NULL;
	g_autoptr(GVariant) item = NULL;
	g_autoptr(GVariant) cargo = NULL;
	GVariantDict dict;
	const gchar *name;
	guint64 id;
	guint32 wagon;

	if (!realm_setup(&realm))
		goto out;
	alice = login(&realm, "alice", TRUE);
	bob = login(&realm, "bob", TRUE);
	enter_town(&realm, alice, "alice", 10.0);
	enter_town(&realm, bob, "bob", 14.0);
	g_assert_cmpint(call(&realm, "alice", LF_ONLINE_ESTATE_ACTION_PARK_WAGON, wagon_args(1, 12.0), NULL),
	                ==, LF_ONLINE_ESTATE_STATUS_OK);

	/* loaded through the item authority, once per intent */
	g_assert_cmpint(call(&realm, "alice", LF_ONLINE_ESTATE_ACTION_LOAD_WAGON,
	                     load_args(1, "load-1", SWORD_STATE), &result), ==, LF_ONLINE_ESTATE_STATUS_OK);
	g_assert_true(g_variant_lookup(result, "cargo", "t", &id));
	g_assert_cmpuint(cargo_count(result), ==, 1);
	g_clear_pointer(&result, g_variant_unref);
	g_assert_cmpint(call(&realm, "alice", LF_ONLINE_ESTATE_ACTION_LOAD_WAGON,
	                     load_args(1, "load-1", SWORD_STATE), &result), ==, LF_ONLINE_ESTATE_STATUS_OK);
	g_assert_cmpuint(cargo_count(result), ==, 1);
	g_clear_pointer(&result, g_variant_unref);
	/* an item the authority refuses; somebody else's wagon; a stranger */
	g_assert_cmpint(call(&realm, "alice", LF_ONLINE_ESTATE_ACTION_LOAD_WAGON,
	                     load_args(1, "load-bad", "{'uid': <uint64 3>}"), NULL), ==,
	                LF_ONLINE_ESTATE_STATUS_INVALID);
	g_assert_cmpint(call(&realm, "bob", LF_ONLINE_ESTATE_ACTION_LOAD_WAGON,
	                     load_args(1, "load-bob", SWORD_STATE), NULL), ==, LF_ONLINE_ESTATE_STATUS_NOT_FOUND);
	g_assert_cmpint(call(&realm, "bob", LF_ONLINE_ESTATE_ACTION_TAKE_CARGO, take_args("alice", 1, id, "take-1"),
	                     NULL), ==, LF_ONLINE_ESTATE_STATUS_REFUSED);

	/* a key: bob opens it, sees the sword and takes it, once */
	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "wagon", "u", 1u);
	g_variant_dict_insert(&dict, "account", "s", "bob");
	g_assert_cmpint(call(&realm, "alice", LF_ONLINE_ESTATE_ACTION_WAGON_KEY, g_variant_dict_end(&dict), NULL),
	                ==, LF_ONLINE_ESTATE_STATUS_OK);
	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "owner", "s", "alice");
	g_variant_dict_insert(&dict, "wagon", "u", 1u);
	g_assert_cmpint(call(&realm, "bob", LF_ONLINE_ESTATE_ACTION_OPEN_WAGON, g_variant_dict_end(&dict), &result),
	                ==, LF_ONLINE_ESTATE_STATUS_OK);
	g_assert_cmpuint(cargo_count(result), ==, 1);
	g_clear_pointer(&result, g_variant_unref);
	g_assert_cmpint(call(&realm, "bob", LF_ONLINE_ESTATE_ACTION_TAKE_CARGO, take_args("alice", 1, id, "take-1"),
	                     &result), ==, LF_ONLINE_ESTATE_STATUS_OK);
	item = g_variant_lookup_value(result, "item", G_VARIANT_TYPE_VARDICT);
	g_assert_nonnull(item);
	g_assert_true(g_variant_lookup(item, "name", "&s", &name));
	g_assert_cmpstr(name, ==, "Steel Longsword");
	g_clear_pointer(&result, g_variant_unref);
	g_assert_cmpint(call(&realm, "bob", LF_ONLINE_ESTATE_ACTION_TAKE_CARGO, take_args("alice", 1, id, "take-1"),
	                     &result), ==, LF_ONLINE_ESTATE_STATUS_OK);
	g_clear_pointer(&result, g_variant_unref);
	g_assert_cmpint(call(&realm, "alice", LF_ONLINE_ESTATE_ACTION_TAKE_CARGO, take_args("alice", 1, id, "take-2"),
	                     NULL), ==, LF_ONLINE_ESTATE_STATUS_NOT_FOUND);

	/* the cargo survives a restart */
	g_assert_cmpint(call(&realm, "alice", LF_ONLINE_ESTATE_ACTION_LOAD_WAGON,
	                     load_args(1, "load-2", SWORD_STATE), NULL), ==, LF_ONLINE_ESTATE_STATUS_OK);
	stop_server(&realm);
	start_server(&realm);
	alice = login(&realm, "alice", FALSE);
	enter_town(&realm, alice, "alice", 10.0);
	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "owner", "s", "alice");
	g_variant_dict_insert(&dict, "wagon", "u", 1u);
	g_assert_cmpint(call(&realm, "alice", LF_ONLINE_ESTATE_ACTION_OPEN_WAGON, g_variant_dict_end(&dict), &result),
	                ==, LF_ONLINE_ESTATE_STATUS_OK);
	g_assert_cmpuint(cargo_count(result), ==, 1);
	g_clear_pointer(&result, g_variant_unref);

	/* unparked: the cargo comes back, a retry answers the same */
	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "wagon", "u", 1u);
	g_variant_dict_insert(&dict, "intent", "s", "back-1");
	g_assert_cmpint(call(&realm, "alice", LF_ONLINE_ESTATE_ACTION_UNPARK_WAGON, g_variant_dict_end(&dict),
	                     &result), ==, LF_ONLINE_ESTATE_STATUS_OK);
	cargo = g_variant_lookup_value(result, "cargo", G_VARIANT_TYPE("aa{sv}"));
	g_assert_nonnull(cargo);
	g_assert_cmpuint(g_variant_n_children(cargo), ==, 1);
	g_assert_true(g_variant_lookup(result, "wagon", "u", &wagon));
	g_assert_cmpuint(wagon, ==, 1);
	g_clear_pointer(&result, g_variant_unref);
	g_clear_pointer(&cargo, g_variant_unref);
	g_assert_cmpuint(lf_server_estate_get_wagon_count(estate_of(&realm)), ==, 0);
	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "wagon", "u", 1u);
	g_variant_dict_insert(&dict, "intent", "s", "back-1");
	g_assert_cmpint(call(&realm, "alice", LF_ONLINE_ESTATE_ACTION_UNPARK_WAGON, g_variant_dict_end(&dict),
	                     &result), ==, LF_ONLINE_ESTATE_STATUS_OK);
	cargo = g_variant_lookup_value(result, "cargo", G_VARIANT_TYPE("aa{sv}"));
	g_assert_cmpuint(g_variant_n_children(cargo), ==, 1);
	g_clear_pointer(&result, g_variant_unref);
	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "wagon", "u", 1u);
	g_variant_dict_insert(&dict, "intent", "s", "back-2");
	g_assert_cmpint(call(&realm, "alice", LF_ONLINE_ESTATE_ACTION_UNPARK_WAGON, g_variant_dict_end(&dict), NULL),
	                ==, LF_ONLINE_ESTATE_STATUS_NOT_FOUND);
	(void)bob;
out:
	realm_teardown(&realm);
}

/* a request breaking the wire's rules closes the connection */
static void
test_malformed(void)
{
	Realm realm;
	g_autoptr(GBytes) frame = NULL;
	g_autoptr(GBytes) data = NULL;
	g_autoptr(GVariant) payload = NULL;
	g_autoptr(GVariant) child = NULL;
	g_autoptr(GVariant) empty = NULL;
	g_autoptr(GVariant) bad = NULL;
	g_autoptr(GError) error = NULL;
	GVariantDict dict;
	LfOnlineClient *client;
	GVariantBuilder nested;

	/* the codec refuses nested request values on both ends */
	g_variant_builder_init(&nested, G_VARIANT_TYPE("as"));
	g_variant_builder_add(&nested, "s", "x");
	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert_value(&dict, "deed", g_variant_builder_end(&nested));
	payload = g_variant_ref_sink(g_variant_new("(tu@a{sv})", (guint64)1, 0u, g_variant_dict_end(&dict)));
	g_assert_null(lf_online_encode(LF_ONLINE_OPCODE_ESTATE, 1, payload, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	child = g_variant_get_child_value(payload, 2);
	g_assert_false(lf_online_estate_args_valid(child, TRUE));
	/* replies may nest; requests may not */
	g_assert_true(lf_online_estate_args_valid(child, FALSE));
	empty = g_variant_ref_sink(g_variant_new_array(G_VARIANT_TYPE("{sv}"), NULL, 0));
	g_assert_true(lf_online_estate_args_valid(empty, TRUE));
	/* but one item state under "item" (load-wagon), checked as the market checks it */
	{
		g_autoptr(GVariant) good = g_variant_ref_sink(load_args(1, "i", SWORD_STATE));
		g_autoptr(GVariant) junk = g_variant_ref_sink(load_args(1, "i", "{'uid': <uint64 3>}"));
		g_autoptr(GVariant) wrapped = NULL;
		g_autoptr(GBytes) encoded = NULL;

		g_assert_true(lf_online_estate_args_valid(good, TRUE));
		g_assert_false(lf_online_estate_args_valid(junk, TRUE));
		wrapped = g_variant_ref_sink(g_variant_new("(tu@a{sv})", (guint64)2,
		                                           (guint32)LF_ONLINE_ESTATE_ACTION_LOAD_WAGON, good));
		encoded = lf_online_encode(LF_ONLINE_OPCODE_ESTATE, 2, wrapped, &error);
		g_assert_no_error(error);
		g_assert_nonnull(encoded);
	}

	if (!realm_setup(&realm))
		goto out;
	client = login(&realm, "eve", TRUE);
	/* hand-built: an action past the last, sent around the encoder */
	bad = g_variant_ref_sink(g_variant_new("(tu@a{sv})", (guint64)1, 999u,
	                                       g_variant_new_array(G_VARIANT_TYPE("{sv}"), NULL, 0)));
	data = g_variant_get_data_as_bytes(bad);
	frame = lrg_mmo_protocol_encode(LF_ONLINE_OPCODE_ESTATE, 100, data, FALSE, &error);
	g_assert_no_error(error);
	g_assert_true(lf_online_client_send_raw(client, frame));
	{
		gint64 deadline = g_get_monotonic_time() + 3 * G_USEC_PER_SEC;

		while (lf_online_client_get_state(client) == LF_ONLINE_STATE_ONLINE &&
		       g_get_monotonic_time() < deadline) {
			realm_iterate(&realm);
			g_usleep(1000);
		}
	}
	g_assert_cmpint(lf_online_client_get_state(client), !=, LF_ONLINE_STATE_ONLINE);
	g_assert_cmpint(lf_online_client_get_refusal(client, NULL), ==, LF_ONLINE_REFUSAL_PROTOCOL);
out:
	realm_teardown(&realm);
}

/* lf.realty without the online feature */
static const gchar realty_script[] =
	"local ok = true\n"
	"local function check(cond, what)\n"
	"  if not cond then lf.log('realty: ' .. what) ; ok = false end\n"
	"end\n"
	"function on_tick(ev)\n"
	"  check(lf.realty.state() == 'disabled', 'state ' .. lf.realty.state())\n"
	"  check(lf.realty.summary() == 0, 'no summary offline')\n"
	"  check(lf.realty.sell('b1-2-3', 100) == 0, 'no sale offline')\n"
	"  check(lf.realty.claim_here(4097, 100) == 0, 'no claim offline')\n"
	"  check(lf.realty.park_wagon(1, 'wagon') == 0, 'no wagon offline')\n"
	"  check(lf.realty.status(1) == '', 'no status')\n"
	"  check(lf.realty.result(1, 'purse') == '', 'no result')\n"
	"  check(lf.realty.purse() == -1, 'no purse')\n"
	"  check(not pcall(lf.realty.sell, 'b1-2-3'), 'missing price')\n"
	"  check(not pcall(lf.realty.invest, 'v1', 'many'), 'units not a number')\n"
	"  check(not pcall(lf.realty.status), 'status needs an id')\n"
	"  if ok then lf.test.quit(0) else lf.test.quit(3) end\n"
	"end\n"
	"lf.on('post-update', 'on_tick')\n";

static void
test_script(void)
{
	LfTsWorld world;
	g_autofree gchar *script = NULL;
	g_autofree gchar *out = NULL;
	gint status;
	const gchar *args[] = { "--no-window", "--new-game", "--quick-start", "--frames", "30",
	                        "--script", NULL, NULL };

	lf_ts_world_setup(&world);
	lf_tm_add_m3_data(world.arena2);
	script = g_build_filename(world.root, "realty.lua", NULL);
	g_assert_true(g_file_set_contents(script, realty_script, -1, NULL));
	args[6] = script;
	status = lf_ts_run_librefall(world.arena2, args, &out, NULL);
	if (status != 0)
		g_printerr("%s\n", out != NULL ? out : "");
	g_assert_cmpint(status, ==, 0);
	lf_ts_world_teardown(&world);
}

/* the gaps unit: coins in a wagon */
static GVariant *
gold_args(
	guint32      wagon,
	const gchar *intent,
	gint64       gold
){
	GVariantDict dict;

	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "wagon", "u", wagon);
	g_variant_dict_insert(&dict, "gold", "x", gold);
	g_variant_dict_insert(&dict, "intent", "s", intent);
	return g_variant_dict_end(&dict);
}

static void
test_cargo_gold(void)
{
	Realm realm;
	LfOnlineClient *alice;
	LfOnlineClient *bob;
	g_autoptr(GVariant) result = NULL;
	g_autoptr(GVariant) cargo = NULL;
	GVariantDict dict;
	gint64 gold;
	guint64 id;

	if (!realm_setup(&realm))
		goto out;
	alice = login(&realm, "alice", TRUE);
	bob = login(&realm, "bob", TRUE);
	enter_town(&realm, alice, "alice", 10.0);
	enter_town(&realm, bob, "bob", 14.0);
	g_assert_cmpint(call(&realm, "alice", LF_ONLINE_ESTATE_ACTION_PARK_WAGON, wagon_args(1, 12.0), NULL),
	                ==, LF_ONLINE_ESTATE_STATUS_OK);

	/* --- 250 gold in, once per intent; an item and coins together, none,
	 * or a negative sum are malformed --- */
	g_assert_cmpint(call(&realm, "alice", LF_ONLINE_ESTATE_ACTION_LOAD_WAGON, gold_args(1, "gold-1", 250),
	                     &result), ==, LF_ONLINE_ESTATE_STATUS_OK);
	g_assert_true(g_variant_lookup(result, "cargo", "t", &id));
	g_assert_cmpuint(cargo_count(result), ==, 1);
	g_clear_pointer(&result, g_variant_unref);
	g_assert_cmpint(call(&realm, "alice", LF_ONLINE_ESTATE_ACTION_LOAD_WAGON, gold_args(1, "gold-1", 250),
	                     &result), ==, LF_ONLINE_ESTATE_STATUS_OK);
	g_assert_cmpuint(cargo_count(result), ==, 1);
	g_clear_pointer(&result, g_variant_unref);
	g_assert_cmpint(call(&realm, "alice", LF_ONLINE_ESTATE_ACTION_LOAD_WAGON, gold_args(1, "gold-bad", -5),
	                     NULL), ==, LF_ONLINE_ESTATE_STATUS_INVALID);
	{
		GVariant *both;

		both = load_args(1, "gold-both", SWORD_STATE);
		g_variant_dict_init(&dict, both);
		g_variant_unref(g_variant_ref_sink(both));
		g_variant_dict_insert(&dict, "gold", "x", (gint64)5);
		g_assert_cmpint(call(&realm, "alice", LF_ONLINE_ESTATE_ACTION_LOAD_WAGON, g_variant_dict_end(&dict),
		                     NULL), ==, LF_ONLINE_ESTATE_STATUS_INVALID);
	}

	/* --- a key holder takes the coins, once --- */
	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "wagon", "u", 1u);
	g_variant_dict_insert(&dict, "account", "s", "bob");
	g_assert_cmpint(call(&realm, "alice", LF_ONLINE_ESTATE_ACTION_WAGON_KEY, g_variant_dict_end(&dict), NULL),
	                ==, LF_ONLINE_ESTATE_STATUS_OK);
	g_assert_cmpint(call(&realm, "bob", LF_ONLINE_ESTATE_ACTION_TAKE_CARGO, take_args("alice", 1, id, "tg-1"),
	                     &result), ==, LF_ONLINE_ESTATE_STATUS_OK);
	g_assert_true(g_variant_lookup(result, "gold", "x", &gold));
	g_assert_cmpint(gold, ==, 250);
	g_assert_null(g_variant_lookup_value(result, "item", NULL));
	g_clear_pointer(&result, g_variant_unref);
	g_assert_cmpint(call(&realm, "bob", LF_ONLINE_ESTATE_ACTION_TAKE_CARGO, take_args("alice", 1, id, "tg-1"),
	                     &result), ==, LF_ONLINE_ESTATE_STATUS_OK);
	g_assert_true(g_variant_lookup(result, "gold", "x", &gold));
	g_assert_cmpint(gold, ==, 250);
	g_clear_pointer(&result, g_variant_unref);
	g_assert_cmpint(call(&realm, "alice", LF_ONLINE_ESTATE_ACTION_TAKE_CARGO, take_args("alice", 1, id, "tg-2"),
	                     NULL), ==, LF_ONLINE_ESTATE_STATUS_NOT_FOUND);

	/* --- coins left in a wagon survive a restart and come back on unpark --- */
	g_assert_cmpint(call(&realm, "alice", LF_ONLINE_ESTATE_ACTION_LOAD_WAGON, gold_args(1, "gold-2", 40),
	                     NULL), ==, LF_ONLINE_ESTATE_STATUS_OK);
	stop_server(&realm);
	start_server(&realm);
	alice = login(&realm, "alice", FALSE);
	enter_town(&realm, alice, "alice", 10.0);
	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "wagon", "u", 1u);
	g_variant_dict_insert(&dict, "intent", "s", "back-g");
	g_assert_cmpint(call(&realm, "alice", LF_ONLINE_ESTATE_ACTION_UNPARK_WAGON, g_variant_dict_end(&dict),
	                     &result), ==, LF_ONLINE_ESTATE_STATUS_OK);
	cargo = g_variant_lookup_value(result, "cargo", G_VARIANT_TYPE("aa{sv}"));
	g_assert_nonnull(cargo);
	g_assert_cmpuint(g_variant_n_children(cargo), ==, 1);
	{
		g_autoptr(GVariant) entry = g_variant_get_child_value(cargo, 0);

		g_assert_true(g_variant_lookup(entry, "gold", "x", &gold));
		g_assert_cmpint(gold, ==, 40);
	}
out:
	realm_teardown(&realm);
}

static gboolean
no_carries(gpointer data)
{
	return lf_online_estate_get_pending_carries(LF_ONLINE_ESTATE(data)) == 0;
}

/* the gaps unit: the client journals a take before sending it; a take
 * asked while offline is kept in the journal and sent at the log-in, and
 * answered once */
static void
test_cargo_journal(void)
{
	Realm realm;
	LfOnlineClient *alice;
	LfOnlineClient *later;
	g_autoptr(LfOnlineEstate) estate = NULL;
	g_autoptr(LfOnlineEstate) again = NULL;
	g_autoptr(GVariant) result = NULL;
	g_autofree gchar *journals = NULL;
	g_autoptr(GError) error = NULL;
	GVariantDict dict;
	guint64 first;
	guint64 second;
	guint64 id;

	if (!realm_setup(&realm))
		goto out;
	journals = g_build_filename(realm.dir, "journals", NULL);
	alice = login(&realm, "alice", TRUE);
	enter_town(&realm, alice, "alice", 10.0);
	g_assert_cmpint(call(&realm, "alice", LF_ONLINE_ESTATE_ACTION_PARK_WAGON, wagon_args(1, 12.0), NULL),
	                ==, LF_ONLINE_ESTATE_STATUS_OK);
	g_assert_cmpint(call(&realm, "alice", LF_ONLINE_ESTATE_ACTION_LOAD_WAGON, gold_args(1, "j-1", 30), &result),
	                ==, LF_ONLINE_ESTATE_STATUS_OK);
	g_assert_true(g_variant_lookup(result, "cargo", "t", &first));
	g_clear_pointer(&result, g_variant_unref);
	g_assert_cmpint(call(&realm, "alice", LF_ONLINE_ESTATE_ACTION_LOAD_WAGON, gold_args(1, "j-2", 70), &result),
	                ==, LF_ONLINE_ESTATE_STATUS_OK);
	g_assert_true(g_variant_lookup(result, "cargo", "t", &second));
	g_clear_pointer(&result, g_variant_unref);

	/* --- online: journaled before it goes, dropped once answered --- */
	estate = lf_online_estate_new(alice);
	lf_online_estate_set_journal_dir(estate, journals);
	g_assert_nonnull(lf_online_estate_get_journal_path(estate));
	id = lf_online_estate_take_cargo(estate, "alice", 1, first);
	g_assert_cmpuint(id, !=, 0);
	g_assert_cmpuint(lf_online_estate_get_pending_carries(estate), ==, 1);
	g_assert_true(g_file_test(lf_online_estate_get_journal_path(estate), G_FILE_TEST_EXISTS));
	g_assert_true(run_until(&realm, no_carries, estate, 10.0));
	g_assert_false(g_file_test(lf_online_estate_get_journal_path(estate), G_FILE_TEST_EXISTS));

	/* --- a take while the game is not online: kept in the journal --- */
	logout(&realm, alice);
	g_clear_object(&estate);
	later = lf_online_client_new();
	g_assert_true(lf_online_client_set_trust_file(later, realm.cert, &error));
	g_ptr_array_add(realm.clients, later);
	again = lf_online_estate_new(later);
	lf_online_estate_set_journal_dir(again, journals);
	g_assert_cmpuint(lf_online_estate_take_cargo(again, "alice", 1, second), ==, 0);
	g_assert_cmpuint(lf_online_estate_get_pending_carries(again), ==, 1);
	/* --- the log-in sends it with its intent once the player stands in
	 * a room; the warden answers once --- */
	g_assert_true(lf_online_client_connect(later, "localhost", lf_server_get_port(realm.server),
	                                       LF_ONLINE_MODE_LOGIN, "alice", PASSWORD, "Alice", NULL));
	g_assert_true(run_until(&realm, settled, later, 30.0));
	g_assert_cmpint(lf_online_client_get_state(later), ==, LF_ONLINE_STATE_ONLINE);
	enter_town(&realm, later, "alice", 10.0);
	/* it waited for the room (the warden checks the reach); then it went */
	lf_online_estate_poll(again);
	g_assert_true(run_until(&realm, no_carries, again, 10.0));
	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "owner", "s", "alice");
	g_variant_dict_insert(&dict, "wagon", "u", 1u);
	g_assert_cmpint(call(&realm, "alice", LF_ONLINE_ESTATE_ACTION_OPEN_WAGON, g_variant_dict_end(&dict), &result),
	                ==, LF_ONLINE_ESTATE_STATUS_OK);
	g_assert_cmpuint(cargo_count(result), ==, 0);
out:
	realm_teardown(&realm);
}

int
main(
	int   argc,
	char *argv[]
){
	g_setenv("GIO_USE_PROXY_RESOLVER", "dummy", TRUE);
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/online/estate/claim-and-sale", test_claim_and_sale);
	g_test_add_func("/online/estate/race", test_race);
	g_test_add_func("/online/estate/as-seen", test_as_seen);
	g_test_add_func("/online/estate/lease-offline", test_lease_offline);
	g_test_add_func("/online/estate/business", test_business);
	g_test_add_func("/online/estate/warden", test_warden);
	g_test_add_func("/online/estate/business-staff", test_business_staff);
	g_test_add_func("/online/estate/cargo", test_cargo);
	g_test_add_func("/online/estate/cargo-gold", test_cargo_gold);
	g_test_add_func("/online/estate/cargo-journal", test_cargo_journal);
	g_test_add_func("/online/estate/malformed", test_malformed);
	g_test_add_func("/online/estate/script", test_script);

	return g_test_run();
}
