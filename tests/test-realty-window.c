/*
 * test-realty-window.c - the realty window end to end against a local
 *                        realm (M18, U18.3)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hermetic: the synthetic world of lf-test-session with the game's
 * windows installed, the player in the test town with a house of
 * lf_tm6_add_building(), and a TLS realm on 127.0.0.1 with a certificate
 * generated in a temporary directory.  The window's player is "wren";
 * a second player, "bob", acts through lf_server_estate_call() (an
 * offline account the server acts for).
 *
 * What is checked, every step by clicks and the input box:
 *   - offline the window does not open and says so; online the online
 *     window's Realty button opens it;
 *   - Claim: Price asks the realm, Claim buys the house;
 *   - Holdings: Let (a typed rent), Sell (a typed price), Unsell, a
 *     typed non-number refused with a note;
 *   - Business: Open (a typed kind), Hire, Price, Shares;
 *   - Shares: an investor's units shown, Pay shares a typed dividend;
 *   - Market: bob's house for sale bought with Buy;
 *   - Holdings: Let with a typed deposit and term ("rent deposit weeks");
 *   - the estate's authority on the server's session (the M18
 *     integration): a lying description is corrected to the town's
 *     facts, an unknown building is not found;
 *   - Warden: M10's wagon parked where the player stands with its cargo
 *     going to the realm, Key, a key holder sees the cargo, Open and Take
 *     into the pack, Unpark bringing the rest back into the wagon;
 *   - the window closes when the feature's estate service goes.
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
	LfOnlineEstate *estate;
	gchar          *dir;
	gchar          *cert;
	gchar          *key;
	LfServerConfig *server_config;
	LfServer       *server;
	gint            house;
	gint            other;
	guint           wagon;
	gboolean        ready;
} Rw;

static void
rw_setup(
	Rw            *t,
	gconstpointer  data
){
	g_autoptr(LfPlayer) player = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *store = NULL;
	GPtrArray *classes;
	LfCareer *career;
	LfWorld *world;
	LfArrivalPoint arrival;

	(void)data;
	memset(t, 0, sizeof(*t));
	lf_ts_world_setup(&t->world);
	g_free(lf_tl_make_spaces_world(t->world.root));
	lf_tm_add_m3_data(t->world.arena2);
	lf_tm6_add_m6_data(t->world.arena2);
	t->session = lf_ts_world_new_session(&t->world);
	classes = lf_session_get_classes(t->session);
	career = (LfCareer *)g_ptr_array_index(classes, LF_TM_QUICK_CLASS_INDEX);
	player = lf_player_new_quick("Wren", career, NULL, lf_session_get_random(t->session));
	lf_session_set_player(t->session, player);
	world = lf_session_get_world(t->session);
	g_assert_true(lf_world_teleport_map_pixel(world, LF_TS_TOWN_X, LF_TS_TOWN_Y, LF_ARRIVAL_ORIGIN, &error));
	g_assert_no_error(error);
	g_assert_true(lf_world_get_arrival(world, &arrival));
	lf_session_teleport_player(t->session, arrival.position);
	lf_world_update(world, arrival.position, 0.0, NULL);
	t->house = lf_tm6_add_building(t->session, LF_BUILDING_TYPE_HOUSE_FOR_SALE, 7, 7, 0, 12, 0, "Hilltop Cottage");
	/* M10: a wagon of the player's with two swords in it */
	{
		g_autoptr(LfSteed) steed = NULL;
		LfSteeds *steeds;
		guint i;

		g_object_set(t->world.config, "steeds-enabled", TRUE, NULL);
		steeds = lf_steeds_get_for_session(t->session);
		g_assert_nonnull(steeds);
		steed = lf_steed_new_wagon(LF_WAGON_SIZE_MEDIUM);
		t->wagon = lf_steeds_add(steeds, steed, &error);
		g_assert_no_error(error);
		g_assert_cmpuint(t->wagon, !=, 0);
		for (i = 0; i < 2; i++) {
			g_autoptr(LfItem) sword = lf_item_new(lf_session_get_item_templates(t->session),
			                                      LF_ITEM_GROUP_WEAPONS, 3, NULL);

			g_assert_nonnull(sword);
			lf_item_collection_add(lf_steeds_get_cargo(steeds, t->wagon), sword);
		}
		g_assert_cmpuint(lf_item_collection_get_count(lf_steeds_get_cargo(steeds, t->wagon)), ==, 2);
	}
	t->other = lf_tm6_add_building(t->session, LF_BUILDING_TYPE_HOUSE2, 7, 7, 1, 8, 0, "Riverside House");

	t->ui = lf_ui_manager_new(t->world.config, t->world.hooks);
	g_assert_true(lf_ui_hud_create(t->ui, t->session, &error));
	g_assert_no_error(error);
	g_assert_true(lf_ui_windows_install(t->ui, t->session, &error));
	g_assert_no_error(error);
	lf_ui_manager_layout(t->ui, 320, 200);

	t->dir = g_dir_make_tmp("lf-realty-window-XXXXXX", &error);
	g_assert_no_error(error);
	t->cert = g_build_filename(t->dir, "cert.pem", NULL);
	t->key = g_build_filename(t->dir, "key.pem", NULL);
	t->client = lf_online_client_new();
	if (!lf_online_tls_generate_self_signed("localhost", 2, t->cert, t->key, &error)) {
		g_assert_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED);
		return;
	}
	store = g_build_filename(t->dir, "realm.db", NULL);
	t->server_config = lf_server_config_new();
	g_object_set(t->server_config, "bind", "127.0.0.1", "port", 0u, "store", store,
	             "tls-certificate", t->cert, "tls-key", t->key, "realm-name", "Test Realm",
	             "auth-burst", 50u, "auth-rate", 50.0, NULL);
	t->server = lf_server_new(t->server_config, &error);
	g_assert_no_error(error);
	g_assert_true(lf_server_start(t->server, &error));
	g_assert_no_error(error);
	g_assert_true(lf_online_client_set_trust_file(t->client, t->cert, &error));
	g_assert_no_error(error);
	t->estate = lf_online_estate_new(t->client);
	t->ready = TRUE;
}

static void
rw_teardown(
	Rw            *t,
	gconstpointer  data
){
	g_autoptr(GDir) dir = NULL;
	const gchar *name;

	(void)data;
	if (t->client != NULL)
		lf_online_client_disconnect(t->client);
	if (t->ui != NULL) {
		lf_ui_realty_window_set_estate(t->ui, NULL);
		lf_ui_online_window_set_client(t->ui, NULL, NULL);
	}
	g_clear_object(&t->estate);
	g_clear_object(&t->client);
	if (t->server != NULL)
		lf_server_stop(t->server);
	g_clear_object(&t->server);
	while (g_main_context_pending(NULL))
		g_main_context_iteration(NULL, FALSE);
	g_clear_object(&t->server_config);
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
}

static void
iterate(Rw *t)
{
	g_main_context_iteration(NULL, FALSE);
	lf_online_client_iterate(t->client);
	lf_server_iterate(t->server);
	g_usleep(1000);
}

static void
wait_settled(Rw *t)
{
	gint64 deadline;
	LfOnlineState state;

	deadline = g_get_monotonic_time() + 30 * G_USEC_PER_SEC;
	do {
		iterate(t);
		state = lf_online_client_get_state(t->client);
	} while (state != LF_ONLINE_STATE_ONLINE && state != LF_ONLINE_STATE_REFUSED &&
	         state != LF_ONLINE_STATE_FAILED && g_get_monotonic_time() < deadline);
	g_assert_cmpint(state, ==, LF_ONLINE_STATE_ONLINE);
}

/* runs the realm until the window's requests are answered */
static void
wait_answers(Rw *t)
{
	gint64 deadline;

	deadline = g_get_monotonic_time() + 10 * G_USEC_PER_SEC;
	do
		iterate(t);
	while (lf_ui_realty_window_is_waiting(t->ui) && g_get_monotonic_time() < deadline);
	g_assert_false(lf_ui_realty_window_is_waiting(t->ui));
	/* the answers of a change ask again: those too */
	do
		iterate(t);
	while (lf_ui_realty_window_is_waiting(t->ui) && g_get_monotonic_time() < deadline);
	g_assert_false(lf_ui_realty_window_is_waiting(t->ui));
}

static LfUiFrame *
frame_of(
	Rw          *t,
	const gchar *name
){
	LfUiFrame *frame;

	frame = lf_ui_manager_get_frame(t->ui, name);
	if (frame == NULL)
		g_error("no frame %s", name);
	return frame;
}

static void
type_into_box(
	Rw          *t,
	const gchar *text
){
	LfUiFrame *frame;
	guint i;

	frame = frame_of(t, "InputBoxPromptField");
	while (lf_ui_input_box_get_text(t->ui)[0] != '\0') {
		g_autoptr(LfHookEvent) ev = lf_hook_event_new(LF_HOOK_UI_EVENT);

		lf_hook_event_set_string(ev, "key", "Backspace");
		lf_ui_frame_run_script(frame, LF_UI_SCRIPT_ON_KEY_DOWN, ev);
	}
	for (i = 0; text[i] != '\0'; i++) {
		g_autoptr(LfHookEvent) ev = NULL;
		gchar key[2];

		key[0] = text[i];
		key[1] = '\0';
		ev = lf_hook_event_new(LF_HOOK_UI_EVENT);
		lf_hook_event_set_string(ev, "key", text[i] == ' ' ? "Space" : key);
		lf_ui_frame_run_script(frame, LF_UI_SCRIPT_ON_KEY_DOWN, ev);
	}
	g_assert_cmpstr(lf_ui_input_box_get_text(t->ui), ==, text);
}

/* shows @tab, finds the row with @text and clicks its button @part */
static void
click_row(
	Rw            *t,
	LfUiRealtyTab  tab,
	const gchar   *text,
	const gchar   *part
){
	g_autofree gchar *name = NULL;
	gint row;

	g_assert_true(lf_ui_realty_window_show_tab(t->ui, tab));
	wait_answers(t);
	row = lf_ui_realty_window_find_row(t->ui, text);
	if (row < 0)
		g_error("no row \"%s\" on tab %d", text, (gint)tab);
	name = g_strdup_printf("Row%d%s", row, part);
	g_assert_true(lf_ui_realty_window_click(t->ui, name));
}

/* clicks a row's button that asks, types @answer, OK, waits */
static void
answer_row(
	Rw            *t,
	LfUiRealtyTab  tab,
	const gchar   *text,
	const gchar   *part,
	const gchar   *answer
){
	click_row(t, tab, text, part);
	g_assert_true(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_INPUT_BOX));
	type_into_box(t, answer);
	g_assert_true(lf_ui_input_box_submit(t->ui));
	wait_answers(t);
}

static void
assert_done(Rw *t)
{
	g_assert_cmpstr(lf_ui_realty_window_get_status(t->ui), ==, "Done.");
}

static gboolean
has_row(
	Rw            *t,
	LfUiRealtyTab  tab,
	const gchar   *text
){
	g_assert_true(lf_ui_realty_window_show_tab(t->ui, tab));
	wait_answers(t);
	return lf_ui_realty_window_find_row(t->ui, text) >= 0;
}

static gint64
purse(
	Rw          *t,
	const gchar *account
){
	return lf_server_estate_get_purse(lf_server_get_estate(t->server), account);
}

/* one estate request of @account, with a deed and up to a number, that must
 * succeed */
static void
must(
	LfServerEstate *estate,
	const gchar    *account,
	guint           action,
	GVariantDict   *dict,
	const gchar    *deed
){
	g_variant_dict_insert(dict, "deed", "s", deed);
	g_assert_cmpint(lf_server_estate_call(estate, account, action, g_variant_dict_end(dict), NULL),
	                ==, LF_ONLINE_ESTATE_STATUS_OK);
}

/* bob takes @deed off the market, lets it to ann and asks 300 for it again */
static void
let_behind_the_window(
	LfServerEstate *estate,
	const gchar    *deed
){
	g_autoptr(GVariant) market = NULL;
	g_autoptr(GVariant) leases = NULL;
	g_autoptr(GVariant) view = NULL;
	GVariantDict dict;
	const gchar *terms;
	gsize i;

	g_assert_true(lf_server_estate_grant(estate, "ann", 100, "test-ann", NULL));
	g_variant_dict_init(&dict, NULL);
	must(estate, "bob", LF_ONLINE_ESTATE_ACTION_CANCEL_SALE, &dict, deed);
	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "rent", "x", (gint64)2);
	g_variant_dict_insert(&dict, "periods", "u", 8u);
	must(estate, "bob", LF_ONLINE_ESTATE_ACTION_OFFER_LEASE, &dict, deed);
	g_assert_cmpint(lf_server_estate_call(estate, "ann", LF_ONLINE_ESTATE_ACTION_MARKET, NULL, &market),
	                ==, LF_ONLINE_ESTATE_STATUS_OK);
	leases = g_variant_lookup_value(market, "leases", G_VARIANT_TYPE("aa{sv}"));
	/* wren's own offer is there too */
	for (i = 0; i < g_variant_n_children(leases); i++) {
		const gchar *id;

		g_clear_pointer(&view, g_variant_unref);
		view = g_variant_get_child_value(leases, i);
		if (g_variant_lookup(view, "deed", "&s", &id) && g_strcmp0(id, deed) == 0)
			break;
	}
	g_assert_cmpuint(i, <, g_variant_n_children(leases));
	g_assert_true(g_variant_lookup(view, "lease-terms", "&s", &terms));
	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "rent", "x", (gint64)2);
	g_variant_dict_insert(&dict, "terms", "s", terms);
	g_variant_dict_insert(&dict, "intent", "s", "ann-lease");
	must(estate, "ann", LF_ONLINE_ESTATE_ACTION_TAKE_LEASE, &dict, deed);
	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "price", "x", (gint64)300);
	must(estate, "bob", LF_ONLINE_ESTATE_ACTION_SELL, &dict, deed);
}

static void
test_window(
	Rw            *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autofree gchar *other = NULL;
	g_autofree gchar *deed = NULL;
	LfServerEstate *server_estate;
	GVariantDict dict;
	gint64 before;
	gint64 deadline;

	(void)data;
	if (!t->ready) {
		g_test_skip("built without GnuTLS: no test certificate");
		return;
	}
	server_estate = lf_server_get_estate(t->server);

	/* the M18 integration: the server's own session decides what a
	 * building is (here the game's session stands in for the server's) */
	{
		g_autoptr(LfServerSessionSource) source = lf_server_session_source_new(t->session);
		g_autoptr(GVariant) honest = NULL;
		g_autoptr(GVariant) lying = NULL;
		g_autoptr(GVariant) result = NULL;
		GVariantDict facts;
		gint64 right;
		gint64 told;

		lf_server_estate_set_authority(server_estate, LF_SERVER_ESTATE_AUTHORITY(source));
		honest = g_variant_ref_sink(lf_online_estate_building_here(t->session, t->house));
		g_assert_cmpint(lf_server_estate_call(server_estate, "bob", LF_ONLINE_ESTATE_ACTION_APPRAISE,
		                                      honest, &result), ==, LF_ONLINE_ESTATE_STATUS_OK);
		g_assert_true(g_variant_lookup(result, "price", "x", &right));
		g_clear_pointer(&result, g_variant_unref);
		/* a palace of quality 20 in a city, says the client: the town says otherwise */
		g_variant_dict_init(&facts, honest);
		g_variant_dict_insert(&facts, "quality", "i", 20);
		g_variant_dict_insert(&facts, "building-type", "i", (gint)LF_BUILDING_TYPE_HOUSE1);
		g_variant_dict_insert(&facts, "town-type", "i", (gint)LF_LOCATION_TYPE_TOWN_CITY);
		lying = g_variant_ref_sink(g_variant_dict_end(&facts));
		g_assert_cmpint(lf_server_estate_call(server_estate, "bob", LF_ONLINE_ESTATE_ACTION_APPRAISE,
		                                      lying, &result), ==, LF_ONLINE_ESTATE_STATUS_OK);
		g_assert_true(g_variant_lookup(result, "price", "x", &told));
		g_assert_cmpint(told, ==, right);
		g_clear_pointer(&result, g_variant_unref);
		/* a building the town does not have */
		g_variant_dict_init(&facts, honest);
		g_variant_dict_insert(&facts, "building-key", "i", 0x7fff00);
		g_assert_cmpint(lf_server_estate_call(server_estate, "bob", LF_ONLINE_ESTATE_ACTION_APPRAISE,
		                                      g_variant_dict_end(&facts), NULL), ==,
		                LF_ONLINE_ESTATE_STATUS_NOT_FOUND);
	}

	/* offline: no window, the action says so */
	g_assert_true(lf_ui_windows_handle_action(t->ui, "realty"));
	g_assert_false(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_REALTY));

	/* online: the online window's Realty button opens it */
	g_assert_true(lf_online_client_connect(t->client, "localhost", lf_server_get_port(t->server),
	                                       LF_ONLINE_MODE_REGISTER, "wren", PASSWORD, "Wren", NULL));
	wait_settled(t);
	g_assert_true(lf_server_estate_grant(server_estate, "wren", 50000, "test-wren", &error));
	g_assert_true(lf_server_estate_grant(server_estate, "bob", 50000, "test-bob", &error));
	g_assert_no_error(error);
	lf_ui_online_window_set_client(t->ui, t->client, t->world.config);
	lf_ui_realty_window_set_estate(t->ui, t->estate);
	g_assert_true(lf_ui_online_window_open(t->ui));
	g_assert_true(lf_ui_online_window_click(t->ui, "Realty"));
	g_assert_true(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_REALTY));
	wait_answers(t);

	/* Claim: the realm's price, then the house */
	click_row(t, LF_UI_REALTY_TAB_CLAIM, "Hilltop Cottage", "A");
	wait_answers(t);
	g_assert_true(has_row(t, LF_UI_REALTY_TAB_CLAIM, "Hilltop Cottage: "));
	before = purse(t, "wren");
	click_row(t, LF_UI_REALTY_TAB_CLAIM, "Hilltop Cottage", "B");
	wait_answers(t);
	assert_done(t);
	g_assert_cmpint(purse(t, "wren"), <, before);
	g_assert_true(has_row(t, LF_UI_REALTY_TAB_HOLDINGS, "Hilltop Cottage"));

	/* Holdings: a typed non-number is refused, a rent lets it, a price sells it */
	answer_row(t, LF_UI_REALTY_TAB_HOLDINGS, "Hilltop Cottage", "A", "abc");
	g_assert_cmpstr(lf_ui_realty_window_get_status(t->ui), ==, "That is not a number the realm takes.");
	answer_row(t, LF_UI_REALTY_TAB_HOLDINGS, "Hilltop Cottage", "B", "20 60 x");
	g_assert_cmpstr(lf_ui_realty_window_get_status(t->ui), ==, "That is not a number the realm takes.");
	answer_row(t, LF_UI_REALTY_TAB_HOLDINGS, "Hilltop Cottage", "B", "20 60 4");
	assert_done(t);
	g_assert_true(has_row(t, LF_UI_REALTY_TAB_HOLDINGS, "to let 20"));
	{
		g_autoptr(GVariant) summary = NULL;
		g_autoptr(GVariant) deeds = NULL;
		g_autoptr(GVariant) first = NULL;
		gint64 deposit;
		guint32 periods;

		g_assert_cmpint(lf_server_estate_call(server_estate, "wren", LF_ONLINE_ESTATE_ACTION_SUMMARY, NULL,
		                                      &summary), ==, LF_ONLINE_ESTATE_STATUS_OK);
		deeds = g_variant_lookup_value(summary, "deeds", G_VARIANT_TYPE("aa{sv}"));
		g_assert_cmpuint(g_variant_n_children(deeds), ==, 1);
		first = g_variant_get_child_value(deeds, 0);
		g_assert_true(g_variant_lookup(first, "deposit", "x", &deposit));
		g_assert_cmpint(deposit, ==, 60);
		g_assert_true(g_variant_lookup(first, "periods", "u", &periods));
		g_assert_cmpuint(periods, ==, 4);
	}
	answer_row(t, LF_UI_REALTY_TAB_HOLDINGS, "Hilltop Cottage", "A", "900");
	assert_done(t);
	g_assert_true(has_row(t, LF_UI_REALTY_TAB_HOLDINGS, "for sale 900"));
	click_row(t, LF_UI_REALTY_TAB_HOLDINGS, "Hilltop Cottage", "A");
	wait_answers(t);
	assert_done(t);
	g_assert_false(has_row(t, LF_UI_REALTY_TAB_HOLDINGS, "for sale"));

	/* Business: a shop, a clerk, prices, shares */
	answer_row(t, LF_UI_REALTY_TAB_BUSINESS, "no business", "A", "shop");
	assert_done(t);
	answer_row(t, LF_UI_REALTY_TAB_BUSINESS, "(shop)", "A", "clerk");
	assert_done(t);
	g_assert_true(has_row(t, LF_UI_REALTY_TAB_BUSINESS, "clerk, skill"));
	answer_row(t, LF_UI_REALTY_TAB_BUSINESS, "prices 100%", "A", "120");
	assert_done(t);
	g_assert_true(has_row(t, LF_UI_REALTY_TAB_BUSINESS, "prices 120%"));
	answer_row(t, LF_UI_REALTY_TAB_BUSINESS, "no shares on offer", "A", "10 5");
	assert_done(t);

	/* Shares: bob buys 2 units, wren pays a dividend of 100 */
	deed = lf_online_estate_deed_id(LF_TS_TOWN_X, LF_TS_TOWN_Y, t->house);
	g_variant_dict_init(&dict, NULL);
	{
		g_autofree gchar *venture = g_strdup_printf("v%s", deed);

		g_variant_dict_insert(&dict, "venture", "s", venture);
	}
	g_variant_dict_insert(&dict, "units", "u", 2u);
	g_variant_dict_insert(&dict, "intent", "s", "bob-shares");
	g_assert_cmpint(lf_server_estate_call(server_estate, "bob", LF_ONLINE_ESTATE_ACTION_INVEST,
	                                      g_variant_dict_end(&dict), NULL), ==, LF_ONLINE_ESTATE_STATUS_OK);
	g_assert_true(has_row(t, LF_UI_REALTY_TAB_SHARES, "2/10 sold"));
	before = purse(t, "bob");
	answer_row(t, LF_UI_REALTY_TAB_SHARES, "Yours:", "A", "100");
	assert_done(t);
	g_assert_cmpint(purse(t, "bob"), ==, before + 100);

	/* Market: bob's house for sale, bought with Buy */
	{
		g_autoptr(GVariant) facts = NULL;
		g_autoptr(GVariant) result = NULL;
		gint64 price;

		facts = g_variant_ref_sink(lf_online_estate_building_here(t->session, t->other));
		g_assert_nonnull(facts);
		g_assert_cmpint(lf_server_estate_call(server_estate, "bob", LF_ONLINE_ESTATE_ACTION_APPRAISE,
		                                      facts, &result), ==, LF_ONLINE_ESTATE_STATUS_OK);
		g_assert_true(g_variant_lookup(result, "price", "x", &price));
		g_variant_dict_init(&dict, facts);
		g_variant_dict_insert(&dict, "price", "x", price);
		g_variant_dict_insert(&dict, "intent", "s", "bob-claim");
		g_assert_cmpint(lf_server_estate_call(server_estate, "bob", LF_ONLINE_ESTATE_ACTION_CLAIM,
		                                      g_variant_dict_end(&dict), NULL), ==, LF_ONLINE_ESTATE_STATUS_OK);
		other = lf_online_estate_deed_id(LF_TS_TOWN_X, LF_TS_TOWN_Y, t->other);
		g_variant_dict_init(&dict, NULL);
		g_variant_dict_insert(&dict, "deed", "s", other);
		g_variant_dict_insert(&dict, "price", "x", (gint64)300);
		g_assert_cmpint(lf_server_estate_call(server_estate, "bob", LF_ONLINE_ESTATE_ACTION_SELL,
		                                      g_variant_dict_end(&dict), NULL), ==, LF_ONLINE_ESTATE_STATUS_OK);
	}
	/* the window shows it free; bob lets it to ann and asks the same price:
	 * wren does not get that by the click, and sees the tenant next */
	g_assert_true(has_row(t, LF_UI_REALTY_TAB_MARKET, "For sale: Riverside House"));
	wait_answers(t);
	g_assert_false(has_row(t, LF_UI_REALTY_TAB_MARKET, "let at"));
	let_behind_the_window(server_estate, other);
	before = purse(t, "wren");
	{
		g_autofree gchar *button = NULL;

		/* what is on the screen, not asked for again as click_row() does */
		button = g_strdup_printf("Row%dA", lf_ui_realty_window_find_row(t->ui, "For sale: Riverside House"));
		g_assert_true(lf_ui_realty_window_click(t->ui, button));
	}
	wait_answers(t);
	g_assert_cmpint(purse(t, "wren"), ==, before);
	g_assert_cmpstr(lf_ui_realty_window_get_status(t->ui), ==,
	                "The realm refuses: the offer changed. Look at it again.");
	g_assert_true(has_row(t, LF_UI_REALTY_TAB_MARKET, "let at 2/1wk, 7 more"));
	before = purse(t, "wren");
	click_row(t, LF_UI_REALTY_TAB_MARKET, "For sale: Riverside House", "A");
	wait_answers(t);
	assert_done(t);
	g_assert_cmpint(purse(t, "wren"), ==, before - 300);
	g_assert_true(has_row(t, LF_UI_REALTY_TAB_HOLDINGS, "Riverside House"));

	/* Warden: in a room, a wagon parked where wren stands, a key, back */
	g_assert_true(lf_online_client_enter(t->client, "exterior:207,213", 10.0, 0.0, 10.0, 0.0));
	deadline = g_get_monotonic_time() + 5 * G_USEC_PER_SEC;
	while (lf_server_get_player_room(t->server, "wren") == NULL && g_get_monotonic_time() < deadline)
		iterate(t);
	/* the client's copy of the authoritative position */
	deadline = g_get_monotonic_time() + 5 * G_USEC_PER_SEC;
	{
		gdouble at[3];

		while (!lf_online_client_get_server_position(t->client, at, NULL) && g_get_monotonic_time() < deadline)
			iterate(t);
	}
	{
		LfSteeds *steeds = lf_steeds_get_for_session(t->session);
		LfItemCollection *pack = lf_entity_get_items(LF_ENTITY(lf_session_get_player(t->session)));
		LfItemCollection *cargo = lf_steeds_get_cargo(steeds, t->wagon);
		g_autoptr(GVariant) result = NULL;
		g_autoptr(GVariant) view = NULL;
		g_autoptr(GVariant) held = NULL;
		GVariantDict args;
		guint packed;

		/* Park reads M10's wagon; its cargo goes to the realm with it */
		click_row(t, LF_UI_REALTY_TAB_WARDEN, "leave it where you stand", "A");
		wait_answers(t);
		wait_answers(t);
		g_assert_cmpuint(lf_server_estate_get_wagon_count(server_estate), ==, 1);
		g_assert_cmpuint(lf_item_collection_get_count(cargo), ==, 0);
		g_assert_false(has_row(t, LF_UI_REALTY_TAB_WARDEN, "leave it where you stand"));
		g_assert_true(has_row(t, LF_UI_REALTY_TAB_WARDEN, "holds 2 items"));
		/* a key: bob sees both swords */
		answer_row(t, LF_UI_REALTY_TAB_WARDEN, "in the warden's care", "B", "bob");
		assert_done(t);
		g_variant_dict_init(&args, NULL);
		g_variant_dict_insert(&args, "wagon", "u", (guint32)t->wagon);
		g_variant_dict_insert(&args, "owner", "s", "wren");
		g_assert_cmpint(lf_server_estate_call(server_estate, "wren", LF_ONLINE_ESTATE_ACTION_OPEN_WAGON,
		                                      g_variant_dict_end(&args), &result), ==, LF_ONLINE_ESTATE_STATUS_OK);
		view = g_variant_lookup_value(result, "wagon", G_VARIANT_TYPE_VARDICT);
		held = g_variant_lookup_value(view, "cargo", G_VARIANT_TYPE("aa{sv}"));
		g_assert_cmpuint(g_variant_n_children(held), ==, 2);
		/* Open, then Take one into the pack */
		click_row(t, LF_UI_REALTY_TAB_WARDEN, "holds 2 items", "B");
		wait_answers(t);
		g_assert_cmpstr(lf_ui_realty_window_get_status(t->ui), ==, "The warden opens the wagon.");
		packed = lf_item_collection_get_count(pack);
		click_row(t, LF_UI_REALTY_TAB_WARDEN, "In Wren's medium", "A");
		wait_answers(t);
		assert_done(t);
		g_assert_cmpuint(lf_item_collection_get_count(pack), ==, packed + 1);
		g_assert_true(has_row(t, LF_UI_REALTY_TAB_WARDEN, "holds 1 items"));
		/* Unpark: the other sword is back in the wagon */
		click_row(t, LF_UI_REALTY_TAB_WARDEN, "in the warden's care", "A");
		wait_answers(t);
		assert_done(t);
		g_assert_cmpuint(lf_server_estate_get_wagon_count(server_estate), ==, 0);
		g_assert_cmpuint(lf_item_collection_get_count(cargo), ==, 1);
	}

	/* the feature stops: the window closes */
	g_assert_true(lf_ui_realty_window_click(t->ui, "Close"));
	g_assert_false(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_REALTY));
	g_assert_true(lf_ui_windows_handle_action(t->ui, "realty"));
	g_assert_true(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_REALTY));
	wait_answers(t);
	lf_ui_realty_window_set_estate(t->ui, NULL);
	g_assert_false(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_REALTY));
}

int
main(
	int   argc,
	char *argv[]
){
	g_setenv("GIO_USE_PROXY_RESOLVER", "dummy", TRUE);
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add("/realty-window/end-to-end", Rw, NULL, rw_setup, test_window, rw_teardown);

	return g_test_run();
}
