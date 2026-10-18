/*
 * test-server-store.c - the server's persistent state: every stored
 *                       format converts step by step to the current one
 *                       (M16, U16.1); the server configuration
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hermetic: the fixtures are hand-written records of every format
 * (tests/fixtures/server/v<N>/, GVariant text, read from the source
 * tree); stores are SQLite files in a temporary directory.
 *
 * What is checked:
 *   - account and realm records of formats 1 .. 4 convert to format 5
 *     (M18: the realm's market section; market records begin at 4)
 *     field by field, the v1 -> v3 jump in one conversion through both
 *     document steps and both section steps;
 *   - a current record converts with no step;
 *   - a newer format is refused (incompatible), a damaged section fails
 *     its step (invalid data) and nothing is returned;
 *   - through a real store: an old record is converted on read, written
 *     back in the current format with the old bytes kept as
 *     "<key>.v<N>", and read again without converting;
 *   - a new realm record is created, the stats section kept across saves;
 *   - the server configuration: YAML, --set, ranges, unknown keys,
 *     validation (TLS pairs, plaintext only on loopback), and every key
 *     is documented in docs/online/server-admin.org.
 */

#include <librefall.h>
#include <libregnum.h>

#include <string.h>
#include <glib/gstdio.h>

static GVariant *
load_fixture(const gchar *relative)
{
	g_autofree gchar *path = NULL;
	g_autofree gchar *text = NULL;
	g_autoptr(GError) error = NULL;
	GVariant *value;

	path = g_build_filename(LF_DEV_PROJECT_DIR, "tests", "fixtures", "server", relative, NULL);
	g_assert_true(g_file_get_contents(path, &text, NULL, &error));
	g_assert_no_error(error);
	value = g_variant_parse(G_VARIANT_TYPE(LRG_SAVE_DOCUMENT_VARIANT_TYPE), text, NULL, NULL,
	                        &error);
	g_assert_no_error(error);
	return g_variant_ref_sink(value);
}

/* the section @name of a converted record, with its version */
static GVariant *
section(
	GVariant    *record,
	const gchar *name,
	guint       *version
){
	g_autoptr(LrgSaveDocument) document = NULL;
	g_autoptr(GError) error = NULL;

	document = lrg_save_document_new_from_variant(record, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(lrg_save_document_get_format_version(document), ==, LF_SERVER_STATE_FORMAT);
	g_assert_true(lrg_save_document_has_section(document, name));
	if (version != NULL)
		*version = lrg_save_document_get_section_version(document, name);
	return g_variant_ref(lrg_save_document_get_section(document, name));
}

static void
assert_profile_v3(
	GVariant    *profile,
	const gchar *display,
	const gchar *space,
	gdouble      x,
	gdouble      y,
	gdouble      z
){
	const gchar *text;
	gdouble px;
	gdouble py;
	gdouble pz;
	gint64 when;

	g_assert_true(g_variant_lookup(profile, "display-name", "&s", &text));
	g_assert_cmpstr(text, ==, display);
	g_assert_true(g_variant_lookup(profile, "space", "&s", &text));
	g_assert_cmpstr(text, ==, space);
	g_assert_true(g_variant_lookup(profile, "position", "(ddd)", &px, &py, &pz));
	g_assert_cmpfloat(px, ==, x);
	g_assert_cmpfloat(py, ==, y);
	g_assert_cmpfloat(pz, ==, z);
	g_assert_true(g_variant_lookup(profile, "role", "&s", &text));
	g_assert_cmpstr(text, ==, "player");
	g_assert_true(g_variant_lookup(profile, "created", "x", &when));
	g_assert_cmpint(when, ==, 0);
	g_assert_true(g_variant_lookup(profile, "last-seen", "x", &when));
	g_assert_cmpint(when, ==, 0);
	/* the old fields are gone, not duplicated */
	g_assert_false(g_variant_lookup(profile, "name", "&s", &text));
	g_assert_false(g_variant_lookup(profile, "zone", "&s", &text));
	g_assert_null(g_variant_lookup_value(profile, "x", NULL));
}

/* v1 -> v3 in one conversion: two document steps, two section steps */
static void
test_account_v1(void)
{
	g_autoptr(GVariant) stored = NULL;
	g_autoptr(GVariant) converted = NULL;
	g_autoptr(GVariant) profile = NULL;
	g_autoptr(GVariant) settings = NULL;
	g_autoptr(GError) error = NULL;
	guint steps;
	guint version;

	stored = load_fixture("v1/account-wren.gvariant");
	converted = lf_server_store_convert(LF_SERVER_RECORD_ACCOUNT, stored, &steps, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(steps, ==, 6);
	profile = section(converted, "profile", &version);
	g_assert_cmpuint(version, ==, 3);
	assert_profile_v3(profile, "Wren", "exterior:100,200", 1.5, 2.0, -3.25);
	settings = section(converted, "settings", &version);
	g_assert_cmpuint(version, ==, 1);
	g_assert_cmpuint(g_variant_n_children(settings), ==, 0);
	{
		g_autoptr(LrgSaveDocument) document = lrg_save_document_new_from_variant(converted, NULL);

		g_assert_false(lrg_save_document_has_section(document, "player"));
	}

	/* a zone the server no longer accepts is dropped, the rest kept */
	g_clear_pointer(&stored, g_variant_unref);
	g_clear_pointer(&converted, g_variant_unref);
	g_clear_pointer(&profile, g_variant_unref);
	stored = load_fixture("v1/account-lost.gvariant");
	converted = lf_server_store_convert(LF_SERVER_RECORD_ACCOUNT, stored, &steps, &error);
	g_assert_no_error(error);
	profile = section(converted, "profile", NULL);
	assert_profile_v3(profile, "Lost Soul", "", 0.0, 0.0, 0.0);
}

static void
test_account_v2(void)
{
	g_autoptr(GVariant) stored = NULL;
	g_autoptr(GVariant) converted = NULL;
	g_autoptr(GVariant) profile = NULL;
	g_autoptr(GError) error = NULL;
	guint steps;

	stored = load_fixture("v2/account-wren.gvariant");
	converted = lf_server_store_convert(LF_SERVER_RECORD_ACCOUNT, stored, &steps, &error);
	g_assert_no_error(error);
	/* the document step 2 -> 3 and the profile step 2 -> 3 */
	g_assert_cmpuint(steps, ==, 4);
	profile = section(converted, "profile", NULL);
	assert_profile_v3(profile, "Wren", "dungeon:101,200", 1.0, 2.0, 3.0);
}

static void
test_account_v3(void)
{
	g_autoptr(GVariant) stored = NULL;
	g_autoptr(GVariant) converted = NULL;
	g_autoptr(GVariant) profile = NULL;
	g_autoptr(GError) error = NULL;
	const gchar *role;
	guint steps;

	stored = load_fixture("v3/account-wren.gvariant");
	converted = lf_server_store_convert(LF_SERVER_RECORD_ACCOUNT, stored, &steps, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(steps, ==, 2);
	profile = section(converted, "profile", NULL);
	g_assert_true(g_variant_lookup(profile, "role", "&s", &role));
	g_assert_cmpstr(role, ==, "moderator");
}

static void
test_realm(void)
{
	g_autoptr(GVariant) stored = NULL;
	g_autoptr(GVariant) converted = NULL;
	g_autoptr(GVariant) realm = NULL;
	g_autoptr(GVariant) stats = NULL;
	g_autoptr(GError) error = NULL;
	const gchar *text;
	gint64 created;
	guint64 next;
	guint32 protocol;
	guint64 logins;
	guint steps;
	guint version;

	/* format 1: both document steps, both realm steps */
	stored = load_fixture("v1/realm.gvariant");
	converted = lf_server_store_convert(LF_SERVER_RECORD_REALM, stored, &steps, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(steps, ==, 6);
	realm = section(converted, "realm", &version);
	g_assert_cmpuint(version, ==, 3);
	g_assert_true(g_variant_lookup(realm, "name", "&s", &text));
	g_assert_cmpstr(text, ==, "Old Realm");
	g_assert_true(g_variant_lookup(realm, "created", "x", &created));
	g_assert_cmpint(created, ==, 1700000000);
	g_assert_true(g_variant_lookup(realm, "motd", "&s", &text));
	g_assert_cmpstr(text, ==, "");
	g_assert_true(g_variant_lookup(realm, "next-entity", "t", &next));
	g_assert_cmpuint(next, ==, 1);
	g_assert_true(g_variant_lookup(realm, "protocol", "u", &protocol));
	g_assert_cmpuint(protocol, ==, LF_ONLINE_PROTOCOL_VERSION);
	stats = section(converted, "stats", &version);
	g_assert_cmpuint(version, ==, 1);
	g_assert_true(g_variant_lookup(stats, "logins", "t", &logins));
	g_assert_cmpuint(logins, ==, 0);

	/* format 2 keeps its message of the day */
	g_clear_pointer(&stored, g_variant_unref);
	g_clear_pointer(&converted, g_variant_unref);
	g_clear_pointer(&realm, g_variant_unref);
	stored = load_fixture("v2/realm.gvariant");
	converted = lf_server_store_convert(LF_SERVER_RECORD_REALM, stored, &steps, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(steps, ==, 4);
	realm = section(converted, "realm", NULL);
	g_assert_true(g_variant_lookup(realm, "motd", "&s", &text));
	g_assert_cmpstr(text, ==, "Mind the rats");
}

/* M18: format 3 -> 4 gives the realm its market counters */
static void
test_realm_v3(void)
{
	g_autoptr(GVariant) stored = NULL;
	g_autoptr(GVariant) converted = NULL;
	g_autoptr(GVariant) realm = NULL;
	g_autoptr(GVariant) stats = NULL;
	g_autoptr(GVariant) market = NULL;
	g_autoptr(GError) error = NULL;
	const gchar *text;
	guint64 next;
	guint64 logins;
	guint steps;
	guint version;

	stored = load_fixture("v3/realm.gvariant");
	converted = lf_server_store_convert(LF_SERVER_RECORD_REALM, stored, &steps, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(steps, ==, 2);
	realm = section(converted, "realm", &version);
	g_assert_cmpuint(version, ==, 3);
	g_assert_true(g_variant_lookup(realm, "motd", "&s", &text));
	g_assert_cmpstr(text, ==, "Mind the market");
	g_assert_true(g_variant_lookup(realm, "next-entity", "t", &next));
	g_assert_cmpuint(next, ==, 4242);
	stats = section(converted, "stats", NULL);
	g_assert_true(g_variant_lookup(stats, "logins", "t", &logins));
	g_assert_cmpuint(logins, ==, 77);
	market = section(converted, "market", &version);
	g_assert_cmpuint(version, ==, 1);
	g_assert_true(g_variant_lookup(market, "next-lot", "t", &next));
	g_assert_cmpuint(next, ==, 1);
	g_assert_true(g_variant_lookup(market, "next-item", "t", &next));
	g_assert_cmpuint(next, ==, 1);
	g_assert_true(g_variant_lookup(market, "next-trade", "t", &next));
	g_assert_cmpuint(next, ==, 1);
}

/* M18 (U18.2): format 4 -> 5 gives the realm its crafting section */
static void
test_realm_v4(void)
{
	g_autoptr(GVariant) stored = NULL;
	g_autoptr(GVariant) converted = NULL;
	g_autoptr(GVariant) market = NULL;
	g_autoptr(GVariant) crafting = NULL;
	g_autoptr(GError) error = NULL;
	g_auto(GStrv) pending = NULL;
	g_auto(GStrv) escrow = NULL;
	guint64 next;
	guint steps;
	guint version;

	stored = load_fixture("v4/realm.gvariant");
	converted = lf_server_store_convert(LF_SERVER_RECORD_REALM, stored, &steps, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(steps, ==, 1);
	market = section(converted, "market", &version);
	g_assert_cmpuint(version, ==, 1);
	g_assert_true(g_variant_lookup(market, "next-lot", "t", &next));
	g_assert_cmpuint(next, ==, 31);
	g_assert_true(g_variant_lookup(market, "escrow", "^as", &escrow));
	g_assert_cmpstr(escrow[0], ==, "brisienna");
	crafting = section(converted, "crafting", &version);
	g_assert_cmpuint(version, ==, 1);
	g_assert_true(g_variant_lookup(crafting, "pending", "^as", &pending));
	g_assert_cmpuint(g_strv_length(pending), ==, 0);
}

/* M18 (U18.2): crafter and board records are current at format 5, refused before */
static void
test_crafting_records(void)
{
	g_autoptr(GVariant) crafter = NULL;
	g_autoptr(GVariant) board = NULL;
	g_autoptr(GVariant) converted = NULL;
	g_autoptr(GVariant) professions = NULL;
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GVariant) journal = NULL;
	g_autoptr(GVariant) entry = NULL;
	g_autoptr(GVariant) orders = NULL;
	g_autoptr(GVariant) entries = NULL;
	g_autoptr(GVariant) old = NULL;
	g_autoptr(GVariant) materials = NULL;
	g_autoptr(LfProfessions) restored = NULL;
	g_autoptr(GError) error = NULL;
	const gchar *text;
	gint64 count;
	guint steps;

	crafter = load_fixture("v5/crafter-wren.gvariant");
	converted = lf_server_store_convert(LF_SERVER_RECORD_CRAFTER, crafter, &steps, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(steps, ==, 0);
	professions = section(converted, "professions", NULL);
	state = g_variant_lookup_value(professions, "state", G_VARIANT_TYPE_VARDICT);
	restored = lf_professions_new(NULL);
	g_assert_true(lf_professions_restore_state(restored, state, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_professions_get_skill(restored, "blacksmithing"), ==, 42);
	g_assert_cmpuint(lf_professions_get_skill(restored, "mining"), ==, 30);
	g_assert_true(lf_professions_knows_recipe(restored, "iron-dagger"));
	journal = g_variant_lookup_value(professions, "journal", G_VARIANT_TYPE("aa{sv}"));
	g_assert_cmpuint(g_variant_n_children(journal), ==, 1);
	entry = g_variant_get_child_value(journal, 0);
	g_assert_true(g_variant_lookup(entry, "status", "&s", &text));
	g_assert_cmpstr(text, ==, "applied");
	g_clear_pointer(&converted, g_variant_unref);

	board = load_fixture("v5/board-realm.gvariant");
	converted = lf_server_store_convert(LF_SERVER_RECORD_BOARD, board, &steps, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(steps, ==, 0);
	orders = section(converted, "orders", NULL);
	entries = g_variant_lookup_value(orders, "entries", G_VARIANT_TYPE("aa{sv}"));
	g_assert_cmpuint(g_variant_n_children(entries), ==, 1);
	g_clear_pointer(&entry, g_variant_unref);
	entry = g_variant_get_child_value(entries, 0);
	g_assert_true(g_variant_lookup(entry, "recipe", "&s", &text));
	g_assert_cmpstr(text, ==, "iron-dagger");
	materials = g_variant_lookup_value(entry, "materials", G_VARIANT_TYPE("a{sx}"));
	g_assert_true(g_variant_lookup(materials, "m-iron-ingot-2", "x", &count));
	g_assert_cmpint(count, ==, 2);

	/* a crafting record older than online crafting is refused */
	old = g_variant_ref_sink(g_variant_parse(G_VARIANT_TYPE(LRG_SAVE_DOCUMENT_VARIANT_TYPE),
		"(uint32 4, {'professions': <@a{sv} {}>}, {'professions': uint32 1})", NULL, NULL, &error));
	g_assert_no_error(error);
	g_assert_null(lf_server_store_convert(LF_SERVER_RECORD_CRAFTER, old, NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INCOMPATIBLE);
}

/* M18: house and mailbox records began at format 4 (one no-op step to 5), refused before */
static void
test_market_records(void)
{
	g_autoptr(GVariant) house = NULL;
	g_autoptr(GVariant) mailbox = NULL;
	g_autoptr(GVariant) converted = NULL;
	g_autoptr(GVariant) listings = NULL;
	g_autoptr(GVariant) entries = NULL;
	g_autoptr(GVariant) first = NULL;
	g_autoptr(GVariant) old = NULL;
	g_autoptr(LfMarketItem) item = NULL;
	g_autoptr(LfServerDelivery) delivery = NULL;
	g_autoptr(GVariant) item_record = NULL;
	g_autoptr(GError) error = NULL;
	guint steps;

	house = load_fixture("v4/house-realm.gvariant");
	converted = lf_server_store_convert(LF_SERVER_RECORD_HOUSE, house, &steps, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(steps, ==, 1);
	listings = section(converted, "listings", NULL);
	entries = g_variant_lookup_value(listings, "entries", G_VARIANT_TYPE("aa{sv}"));
	g_assert_cmpuint(g_variant_n_children(entries), ==, 1);
	first = g_variant_get_child_value(entries, 0);
	item_record = g_variant_lookup_value(first, "item", G_VARIANT_TYPE_VARDICT);
	item = lf_market_item_new_from_variant(item_record, &error);
	g_assert_no_error(error);
	g_assert_cmpstr(lf_market_item_get_id(item), ==, "i3");
	g_assert_cmpstr(lf_market_item_get_name(item), ==, "Steel Longsword");
	g_assert_cmpint(lf_market_item_get_tier(item), ==, LF_ITEM_TIER_RARE);
	g_assert_cmpstr(lf_market_item_get_slot(item), ==, "right-hand");
	g_assert_cmpstr(lf_market_item_get_kind(item), ==, "3:5");
	g_assert_true(lf_server_item_rules_check_state(lf_market_item_get_state(item), &error));
	g_assert_no_error(error);

	g_clear_pointer(&converted, g_variant_unref);
	g_clear_pointer(&entries, g_variant_unref);
	g_clear_pointer(&first, g_variant_unref);
	mailbox = load_fixture("v4/mailbox-wren.gvariant");
	converted = lf_server_store_convert(LF_SERVER_RECORD_MAILBOX, mailbox, &steps, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(steps, ==, 1);
	{
		g_autoptr(GVariant) box = section(converted, "mailbox", NULL);

		entries = g_variant_lookup_value(box, "entries", G_VARIANT_TYPE("aa{sv}"));
	}
	g_assert_cmpuint(g_variant_n_children(entries), ==, 2);
	first = g_variant_get_child_value(entries, 1);
	delivery = lf_server_delivery_new_from_variant(first, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(lf_server_delivery_get_id(delivery), ==, 2);
	g_assert_cmpint(lf_server_delivery_get_kind(delivery), ==, LF_MARKET_DELIVERY_RETURNED);
	g_assert_cmpstr(lf_market_item_get_name(lf_server_delivery_get_item(delivery)), ==, "Iron Dagger");

	/* a market record older than the market is refused, never guessed at */
	old = g_variant_ref_sink(g_variant_parse(G_VARIANT_TYPE(LRG_SAVE_DOCUMENT_VARIANT_TYPE),
		"(uint32 3, {'house': <@a{sv} {}>}, {'house': uint32 1})", NULL, NULL, &error));
	g_assert_no_error(error);
	g_clear_pointer(&converted, g_variant_unref);
	converted = lf_server_store_convert(LF_SERVER_RECORD_HOUSE, old, NULL, &error);
	g_assert_null(converted);
	g_assert_error(error, LF_ERROR, LF_ERROR_INCOMPATIBLE);
	g_clear_error(&error);
}

/* M18: market records and the realm's market section through a store */
static void
test_market_store(void)
{
	g_autoptr(LfServerStore) store = NULL;
	g_autoptr(GVariant) realm = NULL;
	g_autoptr(GVariant) market = NULL;
	g_autoptr(GVariant) sections = NULL;
	g_autoptr(GVariant) house = NULL;
	g_autoptr(GVariant) result = NULL;
	g_autoptr(GError) error = NULL;
	GVariantDict dict;
	GVariantDict outer;
	guint64 next;
	gint32 region;

	store = lf_server_store_new(":memory:", &error);
	g_assert_no_error(error);
	/* a new realm has its market section at once */
	realm = lf_server_store_load_realm(store, "Market Realm", &error);
	g_assert_no_error(error);
	market = lf_server_store_load_realm_section(store, "market", &error);
	g_assert_no_error(error);
	g_assert_true(g_variant_lookup(market, "next-lot", "t", &next));
	g_assert_cmpuint(next, ==, 1);
	g_clear_pointer(&market, g_variant_unref);

	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "next-lot", "t", (guint64)40);
	g_variant_dict_insert(&dict, "next-item", "t", (guint64)41);
	g_variant_dict_insert(&dict, "next-trade", "t", (guint64)42);
	g_assert_true(lf_server_store_save_realm_section(store, "market", g_variant_dict_end(&dict), &error));
	g_assert_no_error(error);
	/* the realm's own saves keep the market section */
	g_assert_true(lf_server_store_save_realm(store, realm, NULL, &error));
	g_assert_no_error(error);
	g_clear_pointer(&realm, g_variant_unref);
	realm = lf_server_store_load_realm(store, "Other", &error);
	g_assert_no_error(error);
	market = lf_server_store_load_realm_section(store, "market", &error);
	g_assert_no_error(error);
	g_assert_true(g_variant_lookup(market, "next-trade", "t", &next));
	g_assert_cmpuint(next, ==, 42);
	/* services may not write the realm's own sections or unknown ones */
	g_assert_false(lf_server_store_save_realm_section(store, "realm",
		g_variant_new_array(G_VARIANT_TYPE("{sv}"), NULL, 0), &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_false(lf_server_store_save_realm_section(store, "loot",
		g_variant_new_array(G_VARIANT_TYPE("{sv}"), NULL, 0), &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);

	/* a house record: no record yet, written, read back */
	result = lf_server_store_load_sections(store, LF_SERVER_RECORD_HOUSE, "region-3", &error);
	g_assert_null(result);
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	g_variant_dict_init(&outer, NULL);
	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "id", "s", "region-3");
	g_variant_dict_insert(&dict, "region", "i", (gint32)3);
	g_variant_dict_insert_value(&outer, "house", g_variant_dict_end(&dict));
	g_assert_true(lf_server_store_save_sections(store, LF_SERVER_RECORD_HOUSE, "region-3",
	                                            g_variant_dict_end(&outer), &error));
	g_assert_no_error(error);
	sections = lf_server_store_load_sections(store, LF_SERVER_RECORD_HOUSE, "region-3", &error);
	g_assert_no_error(error);
	house = g_variant_lookup_value(sections, "house", G_VARIANT_TYPE_VARDICT);
	g_assert_true(g_variant_lookup(house, "region", "i", &region));
	g_assert_cmpint(region, ==, 3);
	/* an unknown section is never written unversioned */
	g_variant_dict_init(&outer, NULL);
	g_variant_dict_insert(&outer, "secret", "s", "x");
	g_assert_false(lf_server_store_save_sections(store, LF_SERVER_RECORD_HOUSE, "region-3",
	                                             g_variant_dict_end(&outer), &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_null(lf_server_store_load_sections(store, LF_SERVER_RECORD_MAILBOX, "../x", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
}

static void
test_refused(void)
{
	g_autoptr(GVariant) newer = NULL;
	g_autoptr(GVariant) damaged = NULL;
	g_autoptr(GVariant) result = NULL;
	g_autoptr(GVariant) wrong = NULL;
	g_autoptr(GError) error = NULL;

	/* a record from a newer server */
	newer = g_variant_ref_sink(g_variant_parse(G_VARIANT_TYPE(LRG_SAVE_DOCUMENT_VARIANT_TYPE),
		"(uint32 6, {'profile': <@a{sv} {}>}, {'profile': uint32 4})", NULL, NULL, &error));
	g_assert_no_error(error);
	result = lf_server_store_convert(LF_SERVER_RECORD_ACCOUNT, newer, NULL, &error);
	g_assert_null(result);
	g_assert_error(error, LF_ERROR, LF_ERROR_INCOMPATIBLE);
	g_clear_error(&error);

	/* a damaged v1 profile: its step fails, nothing comes back */
	damaged = g_variant_ref_sink(g_variant_parse(G_VARIANT_TYPE(LRG_SAVE_DOCUMENT_VARIANT_TYPE),
		"(uint32 1, {'player': <'not a dictionary'>}, {'player': uint32 1})", NULL, NULL, &error));
	g_assert_no_error(error);
	result = lf_server_store_convert(LF_SERVER_RECORD_ACCOUNT, damaged, NULL, &error);
	g_assert_null(result);
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);

	/* not a document at all */
	wrong = g_variant_ref_sink(g_variant_new_string("hello"));
	result = lf_server_store_convert(LF_SERVER_RECORD_REALM, wrong, NULL, &error);
	g_assert_null(result);
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
}

/* writes @record under @key directly, as an old server would have */
static void
plant_record(
	const gchar *path,
	const gchar *key,
	GVariant    *record
){
	g_autoptr(LrgMmoStore) store = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(GBytes) bytes = NULL;
	GVariantBuilder changes;

	store = lrg_mmo_store_new(path, &error);
	g_assert_no_error(error);
	bytes = g_variant_get_data_as_bytes(record);
	g_variant_builder_init(&changes, G_VARIANT_TYPE("a(stay)"));
	g_variant_builder_add(&changes, "(st@ay)", key, (guint64)0,
	                      g_variant_new_from_bytes(G_VARIANT_TYPE_BYTESTRING, bytes, TRUE));
	g_assert_true(lrg_mmo_store_commit(store, g_variant_builder_end(&changes), &error));
	g_assert_no_error(error);
}

static void
test_store_converts(void)
{
	g_autofree gchar *dir = NULL;
	g_autofree gchar *path = NULL;
	g_autoptr(GVariant) old = NULL;
	g_autoptr(GVariant) realm_old = NULL;
	g_autoptr(LfServerStore) store = NULL;
	g_autoptr(GVariant) profile = NULL;
	g_autoptr(GVariant) realm = NULL;
	g_autoptr(GVariant) again = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(LrgMmoStore) raw = NULL;
	g_autoptr(GBytes) backup = NULL;
	g_autoptr(GBytes) current = NULL;
	g_autoptr(GVariant) current_record = NULL;
	const gchar *text;
	guint64 revision;
	guint32 format;

	dir = g_dir_make_tmp("lf-store-XXXXXX", &error);
	g_assert_no_error(error);
	path = g_build_filename(dir, "sub", "realm.db", NULL);
	g_assert_cmpint(g_mkdir_with_parents(dir, 0700), ==, 0);
	{
		g_autofree gchar *sub = g_build_filename(dir, "sub", NULL);

		g_assert_cmpint(g_mkdir_with_parents(sub, 0700), ==, 0);
	}
	old = load_fixture("v1/account-wren.gvariant");
	realm_old = load_fixture("v1/realm.gvariant");
	plant_record(path, "librefall/account/wren", old);
	plant_record(path, "librefall/realm", realm_old);

	store = lf_server_store_new(path, &error);
	g_assert_no_error(error);
	realm = lf_server_store_load_realm(store, "Ignored", &error);
	g_assert_no_error(error);
	g_assert_true(g_variant_lookup(realm, "name", "&s", &text));
	g_assert_cmpstr(text, ==, "Old Realm");
	profile = lf_server_store_load_account(store, "wren", &error);
	g_assert_no_error(error);
	assert_profile_v3(profile, "Wren", "exterior:100,200", 1.5, 2.0, -3.25);
	g_assert_cmpuint(lf_server_store_get_conversions(store), ==, 2);

	/* read again: already current */
	again = lf_server_store_load_account(store, "wren", &error);
	g_assert_no_error(error);
	g_assert_true(g_variant_equal(again, profile));
	g_assert_cmpuint(lf_server_store_get_conversions(store), ==, 2);

	/* the old bytes are kept, the record itself is the current format */
	g_clear_object(&store);
	raw = lrg_mmo_store_new(path, &error);
	g_assert_no_error(error);
	backup = lrg_mmo_store_read(raw, "librefall/account/wren.v1", &revision, &error);
	g_assert_no_error(error);
	g_assert_cmpmem(g_bytes_get_data(backup, NULL), g_bytes_get_size(backup),
	                g_variant_get_data(old), g_variant_get_size(old));
	current = lrg_mmo_store_read(raw, "librefall/account/wren", &revision, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(revision, ==, 2);
	current_record = g_variant_ref_sink(g_variant_new_from_bytes(
		G_VARIANT_TYPE(LRG_SAVE_DOCUMENT_VARIANT_TYPE), current, FALSE));
	g_variant_get_child(current_record, 0, "u", &format);
	g_assert_cmpuint(format, ==, LF_SERVER_STATE_FORMAT);
	g_clear_object(&raw);

	/* missing accounts and bad ids */
	store = lf_server_store_new(path, &error);
	g_assert_no_error(error);
	g_clear_pointer(&profile, g_variant_unref);
	profile = lf_server_store_load_account(store, "nobody", &error);
	g_assert_null(profile);
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	profile = lf_server_store_load_account(store, "../../etc", &error);
	g_assert_null(profile);
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_clear_object(&store);

	{
		g_autofree gchar *sub = g_build_filename(dir, "sub", NULL);
		g_autoptr(GDir) d = g_dir_open(sub, 0, NULL);
		const gchar *name;

		while (d != NULL && (name = g_dir_read_name(d)) != NULL) {
			g_autofree gchar *file = g_build_filename(sub, name, NULL);

			g_unlink(file);
		}
		g_rmdir(sub);
		g_rmdir(dir);
	}
}

static void
test_store_new_realm(void)
{
	g_autoptr(LfServerStore) store = NULL;
	g_autoptr(GVariant) realm = NULL;
	g_autoptr(GVariant) stats = NULL;
	g_autoptr(GError) error = NULL;
	GVariantDict dict;
	const gchar *name;
	guint64 logins;

	store = lf_server_store_new(":memory:", &error);
	g_assert_no_error(error);
	realm = lf_server_store_load_realm(store, "Fresh Realm", &error);
	g_assert_no_error(error);
	g_assert_true(g_variant_lookup(realm, "name", "&s", &name));
	g_assert_cmpstr(name, ==, "Fresh Realm");

	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "logins", "t", (guint64)12);
	g_variant_dict_insert(&dict, "peak-players", "u", (guint32)3);
	g_assert_true(lf_server_store_save_realm(store, realm, g_variant_dict_end(&dict), &error));
	g_assert_no_error(error);
	/* a save without stats keeps the stored ones */
	g_assert_true(lf_server_store_save_realm(store, realm, NULL, &error));
	g_assert_no_error(error);
	g_clear_pointer(&realm, g_variant_unref);
	realm = lf_server_store_load_realm(store, "Other", &error);
	g_assert_no_error(error);
	g_assert_true(g_variant_lookup(realm, "name", "&s", &name));
	g_assert_cmpstr(name, ==, "Fresh Realm");
	stats = lf_server_store_load_stats(store, &error);
	g_assert_no_error(error);
	g_assert_true(g_variant_lookup(stats, "logins", "t", &logins));
	g_assert_cmpuint(logins, ==, 12);
	g_assert_cmpuint(lf_server_store_get_conversions(store), ==, 0);
}

/* --- configuration --- */

static void
test_config(void)
{
	g_autoptr(LfServerConfig) config = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *yaml = NULL;
	g_autofree gchar *docs = NULL;
	g_autofree gchar *docs_path = NULL;
	g_auto(GStrv) keys = NULL;
	guint i;

	config = lf_server_config_new();
	g_assert_cmpuint(lf_server_config_get_port(config), ==, LF_ONLINE_DEFAULT_PORT);
	g_assert_true(lf_server_config_get_allow_guests(config));

	g_assert_true(lf_server_config_load_data(config,
		"realm-name: Iliac\nport: 9000\nmax-speed: 12.5\nallow-guests: no\n", -1, &error));
	g_assert_no_error(error);
	g_assert_cmpstr(lf_server_config_get_realm_name(config), ==, "Iliac");
	g_assert_cmpuint(lf_server_config_get_port(config), ==, 9000);
	g_assert_cmpfloat(lf_server_config_get_max_speed(config), ==, 12.5);
	g_assert_false(lf_server_config_get_allow_guests(config));

	/* one bad key: nothing applied */
	g_assert_false(lf_server_config_load_data(config, "port: 9100\nprot: 1\n", -1, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_CONFIG);
	g_clear_error(&error);
	g_assert_cmpuint(lf_server_config_get_port(config), ==, 9000);
	g_assert_false(lf_server_config_load_data(config, "port: 70000\n", -1, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_CONFIG);
	g_clear_error(&error);
	g_assert_false(lf_server_config_load_data(config, "allow-guests: maybe\n", -1, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_CONFIG);
	g_clear_error(&error);
	g_assert_false(lf_server_config_load_data(config, "- a list\n", -1, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_CONFIG);
	g_clear_error(&error);
	g_assert_false(lf_server_config_set_from_string(config, "nope", "1", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_CONFIG);
	g_clear_error(&error);

	/* validation: TLS or loopback plaintext only */
	g_assert_false(lf_server_config_validate(config, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_CONFIG);
	g_clear_error(&error);
	g_assert_true(lf_server_config_set_from_string(config, "tls-certificate", "/x/cert.pem", &error));
	g_assert_false(lf_server_config_validate(config, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_CONFIG);
	g_clear_error(&error);
	g_assert_true(lf_server_config_set_from_string(config, "tls-key", "/x/key.pem", &error));
	g_assert_true(lf_server_config_validate(config, &error));
	g_assert_no_error(error);
	g_object_set(config, "tls-certificate", "", "tls-key", "", "allow-plaintext", TRUE,
	             "bind", "0.0.0.0", NULL);
	g_assert_false(lf_server_config_validate(config, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_CONFIG);
	g_clear_error(&error);
	g_object_set(config, "bind", "127.0.0.1", NULL);
	g_assert_true(lf_server_config_validate(config, &error));
	g_object_set(config, "room-capacity", 500u, "max-players", 10u, NULL);
	g_assert_false(lf_server_config_validate(config, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_CONFIG);
	g_clear_error(&error);

	/* --print-config is valid YAML that loads back */
	yaml = lf_server_config_to_yaml(config);
	g_assert_nonnull(strstr(yaml, "realm-name: \"Iliac\""));
	{
		g_autoptr(LfServerConfig) back = lf_server_config_new();

		g_assert_true(lf_server_config_load_data(back, yaml, -1, &error));
		g_assert_no_error(error);
		g_assert_cmpstr(lf_server_config_get_realm_name(back), ==, "Iliac");
		g_assert_cmpuint(lf_server_config_get_max_players(back), ==, 10);
	}

	/* every key is documented for administrators */
	docs_path = g_build_filename(LF_DEV_PROJECT_DIR, "docs", "online", "server-admin.org", NULL);
	g_assert_true(g_file_get_contents(docs_path, &docs, NULL, &error));
	g_assert_no_error(error);
	keys = lf_server_config_list_keys();
	g_assert_cmpuint(g_strv_length(keys), >, 10);
	for (i = 0; keys[i] != NULL; i++) {
		g_autofree gchar *needle = g_strdup_printf("=%s=", keys[i]);

		if (strstr(docs, needle) == NULL)
			g_error("server option %s is not documented in docs/online/server-admin.org", keys[i]);
	}
}

int
main(
	int   argc,
	char *argv[]
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/online/store/account-v1", test_account_v1);
	g_test_add_func("/online/store/account-v2", test_account_v2);
	g_test_add_func("/online/store/account-v3", test_account_v3);
	g_test_add_func("/online/store/realm", test_realm);
	g_test_add_func("/online/store/realm-v3", test_realm_v3);
	g_test_add_func("/online/store/market-records", test_market_records);
	g_test_add_func("/online/store/realm-v4", test_realm_v4);
	g_test_add_func("/online/store/crafting-records", test_crafting_records);
	g_test_add_func("/online/store/market-store", test_market_store);
	g_test_add_func("/online/store/refused", test_refused);
	g_test_add_func("/online/store/converts-on-read", test_store_converts);
	g_test_add_func("/online/store/new-realm", test_store_new_realm);
	g_test_add_func("/online/config", test_config);

	return g_test_run();
}
