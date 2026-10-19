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
 *   - account and realm records of formats 1 and 2 convert to format 3
 *     field by field, the v1 -> v3 jump in one conversion through both
 *     document steps and both section steps; format 4 (U16.2) adds the
 *     social, moderation and reports sections and report records;
 *   - a current record converts with no step;
 *   - a newer format is refused (incompatible), a damaged section fails
 *     its step (invalid data) and nothing is returned;
 *   - through a real store: an old record is converted on read, written
 *     back in the current format with the old bytes kept as
 *     "<key>.v<N>", and read again without converting;
 *   - a new realm record is created, the stats section kept across saves;
 *   - U17.1's records: the character fixtures (v1: three section steps,
 *     v2: two, M18's v3: one),
 *     the room memory v1 (two steps) and v2 (one, U17.5) and the world
 *     clock v1 (one step) fixtures, the
 *     cloud fixture's step (inline saves kept), a newer cloud section
 *     refused;
 *   - M18 (U18.1): format 5 gives a format 4 realm its market section;
 *     house and deliveries records begin at format 5 (older ones are
 *     refused) and are read field by field; the realm's market section
 *     through a store, kept across the realm's own saves;
 *   - M18 (U18.2): format 6 gives a format 5 realm its crafting section;
 *     crafter and board records begin at format 6 and are read field by
 *     field;
 *   - M18 (U18.3): format 7 gives a format 6 realm and account their
 *     estate sections; business and warden records begin at format 7
 *     (older ones refused) and are read field by field; the estate's
 *     sections and records through a real store (the inbox kept across
 *     profile saves);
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
	/* g_variant_parse() returns a full reference, never a floating one */
	return value;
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

/* the social and moderation sections a format 3 record gains (U16.2) */
static void
assert_social_defaults(GVariant *record)
{
	g_autoptr(GVariant) social = NULL;
	g_autoptr(GVariant) moderation = NULL;
	g_autoptr(GVariant) friends = NULL;
	g_autofree const gchar **channels = NULL;
	gint64 until;
	guint version;

	social = section(record, "social", &version);
	g_assert_cmpuint(version, ==, 1);
	friends = g_variant_lookup_value(social, "friends", G_VARIANT_TYPE("a{s(us)}"));
	g_assert_nonnull(friends);
	g_assert_cmpuint(g_variant_n_children(friends), ==, 0);
	g_assert_true(g_variant_lookup(social, "channels", "^a&s", &channels));
	g_assert_cmpuint(g_strv_length((gchar **)channels), ==, 2);
	g_assert_cmpstr(channels[0], ==, "realm");
	g_assert_cmpstr(channels[1], ==, "trade");
	moderation = section(record, "moderation", &version);
	g_assert_cmpuint(version, ==, 1);
	g_assert_true(g_variant_lookup(moderation, "muted-until", "x", &until));
	g_assert_cmpint(until, ==, 0);
}

/* v1 -> v4 in one conversion: three document steps, two section steps */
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
	g_assert_cmpuint(steps, ==, 8 + (guint)LF_SERVER_STATE_FORMAT - 7);
	profile = section(converted, "profile", &version);
	g_assert_cmpuint(version, ==, 3);
	assert_profile_v3(profile, "Wren", "exterior:100,200", 1.5, 2.0, -3.25);
	settings = section(converted, "settings", &version);
	g_assert_cmpuint(version, ==, 1);
	g_assert_cmpuint(g_variant_n_children(settings), ==, 0);
	assert_social_defaults(converted);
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
	/* the document steps 2 -> 3 -> 4 and the profile step 2 -> 3 */
	g_assert_cmpuint(steps, ==, 6 + (guint)LF_SERVER_STATE_FORMAT - 7);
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
	/* format 3 -> 4 (U16.2): the social and moderation sections */
	g_assert_cmpuint(steps, ==, 4 + (guint)LF_SERVER_STATE_FORMAT - 7);
	profile = section(converted, "profile", NULL);
	g_assert_true(g_variant_lookup(profile, "role", "&s", &role));
	g_assert_cmpstr(role, ==, "moderator");
	assert_social_defaults(converted);
}

/* format 4 is current: friends, ignores, channels and the mute stay */
static void
test_account_v4(void)
{
	g_autoptr(GVariant) stored = NULL;
	g_autoptr(GVariant) converted = NULL;
	g_autoptr(GVariant) social = NULL;
	g_autoptr(GVariant) moderation = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree const gchar **channels = NULL;
	const gchar *text;
	guint32 state;
	gint64 until;
	guint steps;

	stored = load_fixture("v4/account-dorn.gvariant");
	converted = lf_server_store_convert(LF_SERVER_RECORD_ACCOUNT, stored, &steps, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(steps, ==, 3 + (guint)LF_SERVER_STATE_FORMAT - 7);
	social = section(converted, "social", NULL);
	{
		g_autoptr(GVariant) friends = g_variant_lookup_value(social, "friends",
		                                                     G_VARIANT_TYPE("a{s(us)}"));

		g_assert_true(g_variant_lookup(friends, "wren", "(u&s)", &state, &text));
		g_assert_cmpuint(state, ==, 2);
		g_assert_cmpstr(text, ==, "Wren");
		g_assert_true(g_variant_lookup(friends, "ash", "(u&s)", &state, &text));
		g_assert_cmpuint(state, ==, 1);
	}
	g_assert_true(g_variant_lookup(social, "channels", "^a&s", &channels));
	g_assert_cmpstr(channels[1], ==, "lfg");
	moderation = section(converted, "moderation", NULL);
	g_assert_true(g_variant_lookup(moderation, "muted-until", "x", &until));
	g_assert_cmpint(until, ==, 1900000000);
	g_assert_true(g_variant_lookup(moderation, "mute-reason", "&s", &text));
	g_assert_cmpstr(text, ==, "shouting");
}

/* report records begin at format 4 */
static void
test_report_record(void)
{
	g_autoptr(GVariant) stored = NULL;
	g_autoptr(GVariant) converted = NULL;
	g_autoptr(GVariant) report = NULL;
	g_autoptr(GVariant) older = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree const gchar **context = NULL;
	const gchar *text;
	guint steps;
	guint version;

	stored = load_fixture("v4/report-1.gvariant");
	converted = lf_server_store_convert(LF_SERVER_RECORD_REPORT, stored, &steps, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(steps, ==, 3 + (guint)LF_SERVER_STATE_FORMAT - 7);
	report = section(converted, "report", &version);
	g_assert_cmpuint(version, ==, 1);
	g_assert_true(g_variant_lookup(report, "target", "&s", &text));
	g_assert_cmpstr(text, ==, "pest");
	g_assert_true(g_variant_lookup(report, "context", "^a&s", &context));
	g_assert_cmpuint(g_strv_length((gchar **)context), ==, 2);

	/* no earlier format of a report exists: refused, never guessed */
	older = (g_variant_parse(G_VARIANT_TYPE(LRG_SAVE_DOCUMENT_VARIANT_TYPE),
		"(uint32 3, {'report': <@a{sv} {}>}, {'report': uint32 1})", NULL, NULL, &error));
	g_assert_no_error(error);
	g_assert_null(lf_server_store_convert(LF_SERVER_RECORD_REPORT, older, &steps, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INCOMPATIBLE);
}

/* a groups record of format 3 (U16.3's layout, before U16.2's format 4):
 * one document step to format 4, the groups section kept field by field */
static void
test_groups_v3(void)
{
	g_autoptr(GVariant) stored = NULL;
	g_autoptr(GVariant) converted = NULL;
	g_autoptr(GVariant) groups = NULL;
	g_autoptr(GVariant) list = NULL;
	g_autoptr(GVariant) entry = NULL;
	g_autoptr(GVariant) members = NULL;
	g_autoptr(GError) error = NULL;
	const gchar *text;
	const gchar *display;
	guint64 next;
	guint64 id;
	guint32 cursor;
	guint32 subgroup;
	guint steps;
	guint version;

	stored = load_fixture("v3/groups.gvariant");
	converted = lf_server_store_convert(LF_SERVER_RECORD_GROUPS, stored, &steps, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(steps, ==, 4 + (guint)LF_SERVER_STATE_FORMAT - 7);
	groups = section(converted, "groups", &version);
	g_assert_cmpuint(version, ==, 1);
	g_assert_true(g_variant_lookup(groups, "next-id", "t", &next));
	g_assert_cmpuint(next, ==, 4);
	list = g_variant_lookup_value(groups, "groups", G_VARIANT_TYPE("aa{sv}"));
	g_assert_nonnull(list);
	g_assert_cmpuint(g_variant_n_children(list), ==, 1);
	entry = g_variant_get_child_value(list, 0);
	g_assert_true(g_variant_lookup(entry, "id", "t", &id));
	g_assert_cmpuint(id, ==, 3);
	g_assert_true(g_variant_lookup(entry, "kind", "&s", &text));
	g_assert_cmpstr(text, ==, "raid");
	g_assert_true(g_variant_lookup(entry, "leader", "&s", &text));
	g_assert_cmpstr(text, ==, "wren");
	g_assert_true(g_variant_lookup(entry, "rule", "&s", &text));
	g_assert_cmpstr(text, ==, "master-looter");
	g_assert_true(g_variant_lookup(entry, "master", "&s", &text));
	g_assert_cmpstr(text, ==, "dorn");
	g_assert_true(g_variant_lookup(entry, "threshold", "&s", &text));
	g_assert_cmpstr(text, ==, "rare");
	g_assert_true(g_variant_lookup(entry, "cursor", "u", &cursor));
	g_assert_cmpuint(cursor, ==, 1);
	members = g_variant_lookup_value(entry, "members", G_VARIANT_TYPE("a(ssu)"));
	g_assert_nonnull(members);
	g_assert_cmpuint(g_variant_n_children(members), ==, 3);
	g_variant_get_child(members, 1, "(&s&su)", &text, &display, &subgroup);
	g_assert_cmpstr(text, ==, "dorn");
	g_assert_cmpstr(display, ==, "Dorn Ashby");
	g_assert_cmpuint(subgroup, ==, 0);
	g_variant_get_child(members, 2, "(&s&su)", &text, &display, &subgroup);
	g_assert_cmpstr(text, ==, "pell");
	g_assert_cmpuint(subgroup, ==, 1);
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
	g_assert_cmpuint(steps, ==, 8 + (guint)LF_SERVER_STATE_FORMAT - 7);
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
	g_assert_cmpuint(steps, ==, 6 + (guint)LF_SERVER_STATE_FORMAT - 7);
	realm = section(converted, "realm", NULL);
	g_assert_true(g_variant_lookup(realm, "motd", "&s", &text));
	g_assert_cmpstr(text, ==, "Mind the rats");

	/* format 3 -> 4 (U16.2): the reports section; the rest kept */
	g_clear_pointer(&stored, g_variant_unref);
	g_clear_pointer(&converted, g_variant_unref);
	g_clear_pointer(&realm, g_variant_unref);
	g_clear_pointer(&stats, g_variant_unref);
	stored = load_fixture("v3/realm.gvariant");
	converted = lf_server_store_convert(LF_SERVER_RECORD_REALM, stored, &steps, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(steps, ==, 4 + (guint)LF_SERVER_STATE_FORMAT - 7);
	realm = section(converted, "realm", NULL);
	g_assert_true(g_variant_lookup(realm, "next-entity", "t", &next));
	g_assert_cmpuint(next, ==, 42);
	stats = section(converted, "stats", NULL);
	g_assert_true(g_variant_lookup(stats, "logins", "t", &logins));
	g_assert_cmpuint(logins, ==, 7);
	{
		g_autoptr(GVariant) reports = section(converted, "reports", &version);
		g_autoptr(GVariant) open = NULL;

		g_assert_cmpuint(version, ==, 1);
		g_assert_true(g_variant_lookup(reports, "next", "t", &next));
		g_assert_cmpuint(next, ==, 1);
		open = g_variant_lookup_value(reports, "open", G_VARIANT_TYPE("at"));
		g_assert_cmpuint(g_variant_n_children(open), ==, 0);
	}
}

/* the account sections and the reports through a real store (U16.2) */
static void
test_store_sections(void)
{
	g_autofree gchar *dir = NULL;
	g_autofree gchar *path = NULL;
	g_autoptr(LfServerStore) store = NULL;
	g_autoptr(GVariant) realm = NULL;
	g_autoptr(GVariant) social = NULL;
	g_autoptr(GVariant) report = NULL;
	g_autoptr(GArray) open = NULL;
	g_autoptr(GError) error = NULL;
	GVariantDict dict;
	GVariantBuilder friends;
	const gchar *text;
	guint64 number;

	dir = g_dir_make_tmp("lf-store-XXXXXX", &error);
	g_assert_no_error(error);
	path = g_build_filename(dir, "realm.db", NULL);
	store = lf_server_store_new(path, &error);
	g_assert_no_error(error);
	realm = lf_server_store_load_realm(store, "Realm", &error);
	g_assert_no_error(error);

	/* no record yet: not found; a profile makes one with the defaults */
	g_assert_false(lf_server_store_has_account(store, "dorn"));
	g_assert_null(lf_server_store_load_account_section(store, "dorn", "social", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "display-name", "s", "Dorn");
	g_assert_true(lf_server_store_save_account(store, "dorn", g_variant_dict_end(&dict), &error));
	g_assert_no_error(error);
	g_assert_true(lf_server_store_has_account(store, "dorn"));
	social = lf_server_store_load_account_section(store, "dorn", "social", &error);
	g_assert_no_error(error);
	g_assert_nonnull(social);

	/* a friend kept, then a profile save keeps it too */
	g_variant_builder_init(&friends, G_VARIANT_TYPE("a{s(us)}"));
	g_variant_builder_add(&friends, "{s(us)}", "wren", (guint32)2, "Wren");
	g_variant_dict_init(&dict, social);
	g_variant_dict_insert_value(&dict, "friends", g_variant_builder_end(&friends));
	g_assert_true(lf_server_store_save_account_section(store, "dorn", "social",
	                                                   g_variant_dict_end(&dict), &error));
	g_assert_no_error(error);
	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "display-name", "s", "Dorn the Bold");
	g_assert_true(lf_server_store_save_account(store, "dorn", g_variant_dict_end(&dict), &error));
	g_assert_no_error(error);

	/* bad sections and accounts */
	g_assert_null(lf_server_store_load_account_section(store, "dorn", "nope", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_false(lf_server_store_save_account_section(store, "dorn", "profile",
	                                                    g_variant_new_array(G_VARIANT_TYPE("{sv}"),
	                                                                        NULL, 0), &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_false(lf_server_store_save_account_section(store, "ghost", "social",
	                                                    g_variant_new_array(G_VARIANT_TYPE("{sv}"),
	                                                                        NULL, 0), &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);

	/* reports: numbered, listed open, closed */
	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "reporter", "s", "wren");
	g_variant_dict_insert(&dict, "target", "s", "dorn");
	g_variant_dict_insert(&dict, "reason", "s", "rude");
	number = lf_server_store_add_report(store, g_variant_dict_end(&dict), &error);
	g_assert_no_error(error);
	g_assert_cmpuint(number, ==, 1);
	open = lf_server_store_list_open_reports(store);
	g_assert_cmpuint(open->len, ==, 1);
	g_assert_cmpuint(g_array_index(open, guint64, 0), ==, 1);
	g_clear_object(&store);
	g_clear_pointer(&open, g_array_unref);
	g_clear_pointer(&realm, g_variant_unref);
	g_clear_pointer(&social, g_variant_unref);

	/* a new store object: everything was written */
	store = lf_server_store_new(path, &error);
	g_assert_no_error(error);
	realm = lf_server_store_load_realm(store, "Realm", &error);
	g_assert_no_error(error);
	social = lf_server_store_load_account_section(store, "dorn", "social", &error);
	g_assert_no_error(error);
	{
		g_autoptr(GVariant) list = g_variant_lookup_value(social, "friends",
		                                                  G_VARIANT_TYPE("a{s(us)}"));
		guint32 state;

		g_assert_true(g_variant_lookup(list, "wren", "(u&s)", &state, &text));
		g_assert_cmpuint(state, ==, 2);
	}
	{
		g_autoptr(GVariant) profile = lf_server_store_load_account(store, "dorn", &error);

		g_assert_true(g_variant_lookup(profile, "display-name", "&s", &text));
		g_assert_cmpstr(text, ==, "Dorn the Bold");
	}
	report = lf_server_store_load_report(store, 1, &error);
	g_assert_no_error(error);
	g_assert_true(g_variant_lookup(report, "status", "&s", &text));
	g_assert_cmpstr(text, ==, "open");
	g_assert_true(lf_server_store_close_report(store, 1, "console", &error));
	g_assert_no_error(error);
	g_assert_false(lf_server_store_close_report(store, 1, "console", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	open = lf_server_store_list_open_reports(store);
	g_assert_cmpuint(open->len, ==, 0);
	g_clear_pointer(&report, g_variant_unref);
	report = lf_server_store_load_report(store, 1, &error);
	g_assert_true(g_variant_lookup(report, "closed-by", "&s", &text));
	g_assert_cmpstr(text, ==, "console");
	g_assert_null(lf_server_store_load_report(store, 99, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	/* the numbering goes on after a restart */
	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "reporter", "s", "dorn");
	number = lf_server_store_add_report(store, g_variant_dict_end(&dict), &error);
	g_assert_no_error(error);
	g_assert_cmpuint(number, ==, 2);
	g_clear_object(&store);

	{
		g_autoptr(GDir) d = g_dir_open(dir, 0, NULL);
		const gchar *name;

		while (d != NULL && (name = g_dir_read_name(d)) != NULL) {
			g_autofree gchar *file = g_build_filename(dir, name, NULL);

			g_unlink(file);
		}
		g_rmdir(dir);
	}
}

/* M18 (U18.1): format 4 -> 5 gives the realm its market counters */
static void
test_realm_v4(void)
{
	g_autoptr(GVariant) stored = NULL;
	g_autoptr(GVariant) converted = NULL;
	g_autoptr(GVariant) realm = NULL;
	g_autoptr(GVariant) stats = NULL;
	g_autoptr(GVariant) reports = NULL;
	g_autoptr(GVariant) market = NULL;
	g_autoptr(GError) error = NULL;
	const gchar *text;
	guint64 next;
	guint64 logins;
	guint steps;
	guint version;

	stored = load_fixture("v4/realm.gvariant");
	converted = lf_server_store_convert(LF_SERVER_RECORD_REALM, stored, &steps, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(steps, ==, 3 + (guint)LF_SERVER_STATE_FORMAT - 7);
	realm = section(converted, "realm", &version);
	g_assert_cmpuint(version, ==, 3);
	g_assert_true(g_variant_lookup(realm, "motd", "&s", &text));
	g_assert_cmpstr(text, ==, "Mind the market");
	g_assert_true(g_variant_lookup(realm, "next-entity", "t", &next));
	g_assert_cmpuint(next, ==, 4242);
	stats = section(converted, "stats", NULL);
	g_assert_true(g_variant_lookup(stats, "logins", "t", &logins));
	g_assert_cmpuint(logins, ==, 77);
	reports = section(converted, "reports", NULL);
	g_assert_true(g_variant_lookup(reports, "next", "t", &next));
	g_assert_cmpuint(next, ==, 3);
	market = section(converted, "market", &version);
	g_assert_cmpuint(version, ==, 1);
	g_assert_true(g_variant_lookup(market, "next-lot", "t", &next));
	g_assert_cmpuint(next, ==, 1);
	g_assert_true(g_variant_lookup(market, "next-item", "t", &next));
	g_assert_cmpuint(next, ==, 1);
	g_assert_true(g_variant_lookup(market, "next-trade", "t", &next));
	g_assert_cmpuint(next, ==, 1);
}

/* M18 (U18.1): house and deliveries records are current at format 5,
 * refused before */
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

	house = load_fixture("v5/house-realm.gvariant");
	converted = lf_server_store_convert(LF_SERVER_RECORD_HOUSE, house, &steps, &error);
	g_assert_no_error(error);
	/* the format steps, the gaps unit's history 1 -> 2 and (G4) listings 1 -> 2 */
	g_assert_cmpuint(steps, ==, (guint)LF_SERVER_STATE_FORMAT - 5 + 2);
	{
		g_autoptr(GVariant) history = NULL;
		g_autoptr(GVariant) kinds = NULL;
		g_autoptr(GVariant) sales = NULL;
		const gchar *buyer;
		gint64 price;
		gint64 time;
		guint version;

		history = section(converted, "history", &version);
		g_assert_cmpuint(version, ==, 2);
		kinds = g_variant_lookup_value(history, "kinds", G_VARIANT_TYPE_VARDICT);
		sales = g_variant_lookup_value(kinds, "3:5", G_VARIANT_TYPE("a(xxs)"));
		g_assert_nonnull(sales);
		g_assert_cmpuint(g_variant_n_children(sales), ==, 2);
		g_variant_get_child(sales, 1, "(xx&s)", &price, &time, &buyer);
		g_assert_cmpint(price, ==, 410);
		g_assert_cmpint(time, ==, 1759995000);
		g_assert_cmpstr(buyer, ==, "");
	}
	listings = section(converted, "listings", NULL);
	entries = g_variant_lookup_value(listings, "entries", G_VARIANT_TYPE("aa{sv}"));
	g_assert_cmpuint(g_variant_n_children(entries), ==, 1);
	first = g_variant_get_child_value(entries, 0);
	/* G4: a v1 listing is an auction lot, no bulk units */
	{
		guint version;
		guint32 units;
		guint32 sold;

		g_clear_pointer(&listings, g_variant_unref);
		listings = section(converted, "listings", &version);
		g_assert_cmpuint(version, ==, 2);
		g_assert_true(g_variant_lookup(first, "units", "u", &units));
		g_assert_true(g_variant_lookup(first, "sold", "u", &sold));
		g_assert_cmpuint(units, ==, 0);
		g_assert_cmpuint(sold, ==, 0);
	}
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
	mailbox = load_fixture("v5/deliveries-wren.gvariant");
	converted = lf_server_store_convert(LF_SERVER_RECORD_DELIVERIES, mailbox, &steps, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(steps, ==, (guint)LF_SERVER_STATE_FORMAT - 5);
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
	old = g_variant_parse(G_VARIANT_TYPE(LRG_SAVE_DOCUMENT_VARIANT_TYPE),
		"(uint32 4, {'house': <@a{sv} {}>}, {'house': uint32 1})", NULL, NULL, &error);
	g_assert_no_error(error);
	g_clear_pointer(&converted, g_variant_unref);
	converted = lf_server_store_convert(LF_SERVER_RECORD_HOUSE, old, NULL, &error);
	g_assert_null(converted);
	g_assert_error(error, LF_ERROR, LF_ERROR_INCOMPATIBLE);
	g_clear_error(&error);
}

/* M18 (U18.2): format 5 -> 6 gives the realm its crafting section */
static void
test_realm_v5(void)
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

	stored = load_fixture("v5/realm.gvariant");
	converted = lf_server_store_convert(LF_SERVER_RECORD_REALM, stored, &steps, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(steps, ==, (guint)LF_SERVER_STATE_FORMAT - 5);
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

/* M18 (U18.2): crafter and board records are current at format 6,
 * refused before */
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

	crafter = load_fixture("v6/crafter-wren.gvariant");
	converted = lf_server_store_convert(LF_SERVER_RECORD_CRAFTER, crafter, &steps, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(steps, ==, (guint)LF_SERVER_STATE_FORMAT - 6);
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

	board = load_fixture("v6/board-realm.gvariant");
	converted = lf_server_store_convert(LF_SERVER_RECORD_BOARD, board, &steps, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(steps, ==, (guint)LF_SERVER_STATE_FORMAT - 6);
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
	old = g_variant_parse(G_VARIANT_TYPE(LRG_SAVE_DOCUMENT_VARIANT_TYPE),
		"(uint32 5, {'professions': <@a{sv} {}>}, {'professions': uint32 1})", NULL, NULL, &error);
	g_assert_no_error(error);
	g_assert_null(lf_server_store_convert(LF_SERVER_RECORD_CRAFTER, old, NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INCOMPATIBLE);
}

/* M18 (U18.3): format 6 -> 7 gives a realm its estate section and an
 * account its empty estate inbox */
static void
test_estate_v6(void)
{
	g_autoptr(GVariant) stored = NULL;
	g_autoptr(GVariant) converted = NULL;
	g_autoptr(GVariant) realm = NULL;
	g_autoptr(GVariant) estate = NULL;
	g_autoptr(GVariant) businesses = NULL;
	g_autoptr(GVariant) inbox = NULL;
	g_autoptr(GVariant) social = NULL;
	g_autoptr(GVariant) crafting = NULL;
	g_autoptr(GError) error = NULL;
	guint64 next;
	guint64 week;
	gint64 earned;
	guint steps;
	guint version;

	stored = load_fixture("v6/realm.gvariant");
	converted = lf_server_store_convert(LF_SERVER_RECORD_REALM, stored, &steps, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(steps, ==, (guint)LF_SERVER_STATE_FORMAT - 6);
	realm = section(converted, "realm", NULL);
	g_assert_true(g_variant_lookup(realm, "next-entity", "t", &next));
	g_assert_cmpuint(next, ==, 4711);
	crafting = section(converted, "crafting", &version);
	g_assert_cmpuint(version, ==, 1);
	estate = section(converted, "estate", &version);
	g_assert_cmpuint(version, ==, 1);
	g_assert_true(g_variant_lookup(estate, "week", "t", &week));
	g_assert_cmpuint(week, ==, 0);
	businesses = g_variant_lookup_value(estate, "businesses", G_VARIANT_TYPE_STRING_ARRAY);
	g_assert_cmpuint(g_variant_n_children(businesses), ==, 0);

	g_clear_pointer(&stored, g_variant_unref);
	g_clear_pointer(&converted, g_variant_unref);
	g_clear_pointer(&estate, g_variant_unref);
	stored = load_fixture("v6/account-wren.gvariant");
	converted = lf_server_store_convert(LF_SERVER_RECORD_ACCOUNT, stored, &steps, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(steps, ==, (guint)LF_SERVER_STATE_FORMAT - 6);
	social = section(converted, "social", NULL);
	g_assert_nonnull(social);
	estate = section(converted, "estate", &version);
	g_assert_cmpuint(version, ==, 1);
	inbox = g_variant_lookup_value(estate, "inbox", G_VARIANT_TYPE("a(sx)"));
	g_assert_nonnull(inbox);
	g_assert_cmpuint(g_variant_n_children(inbox), ==, 0);
	g_assert_true(g_variant_lookup(estate, "earned", "x", &earned));
	g_assert_cmpint(earned, ==, 0);
}

/* M18 (U18.3): a current account, its inbox read as written */
static void
test_account_v7(void)
{
	g_autoptr(GVariant) stored = NULL;
	g_autoptr(GVariant) converted = NULL;
	g_autoptr(GVariant) estate = NULL;
	g_autoptr(GVariant) inbox = NULL;
	g_autoptr(GError) error = NULL;
	const gchar *what;
	gint64 amount;
	gint64 earned;
	guint steps;

	stored = load_fixture("v7/account-wren.gvariant");
	converted = lf_server_store_convert(LF_SERVER_RECORD_ACCOUNT, stored, &steps, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(steps, ==, (guint)LF_SERVER_STATE_FORMAT - 7);
	estate = section(converted, "estate", NULL);
	g_assert_true(g_variant_lookup(estate, "earned", "x", &earned));
	g_assert_cmpint(earned, ==, 528);
	inbox = g_variant_lookup_value(estate, "inbox", G_VARIANT_TYPE("a(sx)"));
	g_assert_cmpuint(g_variant_n_children(inbox), ==, 2);
	g_variant_get_child(inbox, 1, "(&sx)", &what, &amount);
	g_assert_cmpstr(what, ==, "Wren's Sundries week");
	g_assert_cmpint(amount, ==, -12);
}

/* M18 (U18.3): the estate's record kinds: current at format 7, nothing
 * older exists */
static void
test_estate_records(void)
{
	g_autoptr(GVariant) stored = NULL;
	g_autoptr(GVariant) converted = NULL;
	g_autoptr(GVariant) business = NULL;
	g_autoptr(GVariant) staff = NULL;
	g_autoptr(GVariant) wagons = NULL;
	g_autoptr(GVariant) list = NULL;
	g_autoptr(GVariant) older = NULL;
	g_autoptr(GVariant) result = NULL;
	g_autoptr(GError) error = NULL;
	const gchar *text;
	guint64 week;
	guint steps;
	guint version;

	stored = load_fixture("v7/business-b207-213-40.gvariant");
	converted = lf_server_store_convert(LF_SERVER_RECORD_BUSINESS, stored, &steps, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(steps, ==, (guint)LF_SERVER_STATE_FORMAT - 7);
	business = section(converted, "business", &version);
	g_assert_cmpuint(version, ==, 1);
	g_assert_true(g_variant_lookup(business, "name", "&s", &text));
	g_assert_cmpstr(text, ==, "Wren's Sundries");
	g_assert_true(g_variant_lookup(business, "week", "t", &week));
	g_assert_cmpuint(week, ==, 20721);
	staff = g_variant_lookup_value(business, "staff", G_VARIANT_TYPE("a(siii)"));
	g_assert_cmpuint(g_variant_n_children(staff), ==, 2);

	g_clear_pointer(&stored, g_variant_unref);
	g_clear_pointer(&converted, g_variant_unref);
	/* "wagons" v1 (U18.3's layout): the integration's step 1 -> 2 gives
	 * every wagon an empty cargo (v1's stayed in the owner's game) */
	stored = load_fixture("v7/warden.gvariant");
	converted = lf_server_store_convert(LF_SERVER_RECORD_WARDEN, stored, &steps, &error);
	g_assert_no_error(error);
	/* the format steps after 7, then wagons 1 -> 2 -> 3 (the gaps unit) */
	g_assert_cmpuint(steps, ==, (guint)LF_SERVER_STATE_FORMAT - 7 + 2);
	wagons = section(converted, "wagons", &version);
	g_assert_cmpuint(version, ==, 3);
	list = g_variant_lookup_value(wagons, "wagons", G_VARIANT_TYPE("aa{sv}"));
	g_assert_cmpuint(g_variant_n_children(list), ==, 2);
	{
		g_autoptr(GVariant) returned = NULL;
		guint i;

		for (i = 0; i < 2; i++) {
			g_autoptr(GVariant) wagon = g_variant_get_child_value(list, i);
			g_autoptr(GVariant) cargo = g_variant_lookup_value(wagon, "cargo", G_VARIANT_TYPE("aa{sv}"));
			g_autoptr(GVariant) taken = g_variant_lookup_value(wagon, "taken", G_VARIANT_TYPE("aa{sv}"));
			const gchar *owner;
			guint64 next;

			g_assert_nonnull(cargo);
			g_assert_cmpuint(g_variant_n_children(cargo), ==, 0);
			g_assert_nonnull(taken);
			g_assert_true(g_variant_lookup(wagon, "next-cargo", "t", &next));
			g_assert_cmpuint(next, ==, 1);
			/* everything v1 held is kept */
			g_assert_true(g_variant_lookup(wagon, "owner", "&s", &owner));
			g_assert_cmpstr(owner, ==, "wren");
		}
		returned = g_variant_lookup_value(wagons, "returned", G_VARIANT_TYPE_VARDICT);
		g_assert_nonnull(returned);
		g_assert_cmpuint(g_variant_n_children(returned), ==, 0);
	}
	/* the gaps unit: "wagons" v2 (the M18 integration's) takes the step
	 * 2 -> 3 alone (coins may be cargo now; its items are kept) */
	{
		g_autoptr(GVariant) v2 = NULL;
		g_autoptr(GVariant) moved = NULL;
		g_autoptr(GVariant) moved_wagons = NULL;
		g_autoptr(GVariant) moved_list = NULL;
		g_autoptr(GVariant) first = NULL;
		guint64 next;

		v2 = load_fixture("v7/warden-v2.gvariant");
		moved = lf_server_store_convert(LF_SERVER_RECORD_WARDEN, v2, &steps, &error);
		g_assert_no_error(error);
		g_assert_cmpuint(steps, ==, (guint)LF_SERVER_STATE_FORMAT - 7 + 1);
		moved_wagons = section(moved, "wagons", &version);
		g_assert_cmpuint(version, ==, 3);
		moved_list = g_variant_lookup_value(moved_wagons, "wagons", G_VARIANT_TYPE("aa{sv}"));
		g_assert_cmpuint(g_variant_n_children(moved_list), ==, 1);
		first = g_variant_get_child_value(moved_list, 0);
		g_assert_true(g_variant_lookup(first, "next-cargo", "t", &next));
		g_assert_cmpuint(next, ==, 5);
	}
	/* a broken v1 section fails its step, nothing comes back */
	{
		g_autoptr(GVariant) broken = NULL;
		g_autoptr(GVariant) none = NULL;
		g_autoptr(GError) local = NULL;
		g_autofree gchar *text = g_strdup_printf("(uint32 %u, {'wagons': <{'wagons': <'no'>}>}, {'wagons': uint32 1})",
		                                         (guint)LF_SERVER_STATE_FORMAT);

		broken = g_variant_parse(G_VARIANT_TYPE(LRG_SAVE_DOCUMENT_VARIANT_TYPE), text, NULL, NULL, &local);
		g_assert_no_error(local);
		none = lf_server_store_convert(LF_SERVER_RECORD_WARDEN, broken, NULL, &local);
		g_assert_null(none);
		g_assert_error(local, LF_ERROR, LF_ERROR_INVALID_DATA);
	}

	/* no server wrote a business before format 7: such a record is refused */
	older = g_variant_parse(G_VARIANT_TYPE(LRG_SAVE_DOCUMENT_VARIANT_TYPE),
		"(uint32 6, {'business': <@a{sv} {}>}, {'business': uint32 1})", NULL, NULL, &error);
	g_assert_no_error(error);
	result = lf_server_store_convert(LF_SERVER_RECORD_BUSINESS, older, NULL, &error);
	g_assert_null(result);
	g_assert_error(error, LF_ERROR, LF_ERROR_INCOMPATIBLE);
}

/* M18 (U18.3): the estate's sections and records through a real store */
static void
test_store_estate(void)
{
	g_autoptr(LfServerStore) store = NULL;
	g_autoptr(GVariant) realm = NULL;
	g_autoptr(GVariant) profile = NULL;
	g_autoptr(GVariant) estate = NULL;
	g_autoptr(GVariant) stats = NULL;
	g_autoptr(GVariant) business = NULL;
	g_autoptr(GVariant) wagons = NULL;
	g_autoptr(GError) error = NULL;
	GVariantDict dict;
	GVariantBuilder inbox;
	const gchar *text;
	gint64 earned;
	guint64 logins;
	guint64 week;

	store = lf_server_store_new(":memory:", &error);
	g_assert_no_error(error);
	g_assert_nonnull(lf_server_store_get_backend(store));
	realm = lf_server_store_load_realm(store, "Estate Realm", &error);
	g_assert_no_error(error);
	/* a new realm has an empty estate section */
	estate = lf_server_store_load_realm_section(store, "estate", &error);
	g_assert_no_error(error);
	g_assert_nonnull(estate);
	g_clear_pointer(&estate, g_variant_unref);
	g_assert_null(lf_server_store_load_realm_section(store, "nothing", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);

	/* the realm's estate section, written beside the stats it keeps */
	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "logins", "t", (guint64)7);
	g_variant_dict_insert(&dict, "peak-players", "u", (guint32)2);
	g_assert_true(lf_server_store_save_realm(store, realm, g_variant_dict_end(&dict), &error));
	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "week", "t", (guint64)99);
	g_variant_dict_insert(&dict, "sweeps", "t", (guint64)1);
	g_variant_dict_insert_value(&dict, "businesses", g_variant_new_strv((const gchar *[]){ "b1-1-1" }, 1));
	g_assert_true(lf_server_store_save_realm_section(store, "estate", g_variant_dict_end(&dict), &error));
	g_assert_no_error(error);
	g_assert_true(lf_server_store_save_realm(store, realm, NULL, &error));
	g_assert_no_error(error);
	g_clear_pointer(&realm, g_variant_unref);
	realm = lf_server_store_load_realm(store, "Other", &error);
	g_assert_no_error(error);
	estate = lf_server_store_load_realm_section(store, "estate", &error);
	g_assert_no_error(error);
	g_assert_true(g_variant_lookup(estate, "week", "t", &week));
	g_assert_cmpuint(week, ==, 99);
	g_clear_pointer(&estate, g_variant_unref);

	/* an account with a profile: the estate inbox written while it is away,
	 * the profile kept, and the next profile save keeping the inbox */
	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "display-name", "s", "Wren");
	g_assert_true(lf_server_store_save_account(store, "wren", g_variant_dict_end(&dict), &error));
	g_assert_no_error(error);
	g_variant_builder_init(&inbox, G_VARIANT_TYPE("a(sx)"));
	g_variant_builder_add(&inbox, "(sx)", "rent of a flat", (gint64)20);
	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert_value(&dict, "inbox", g_variant_builder_end(&inbox));
	g_variant_dict_insert(&dict, "earned", "x", (gint64)20);
	g_assert_true(lf_server_store_save_account_section(store, "wren", "estate", g_variant_dict_end(&dict), &error));
	g_assert_no_error(error);
	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "display-name", "s", "Wren the Second");
	g_assert_true(lf_server_store_save_account(store, "wren", g_variant_dict_end(&dict), &error));
	estate = lf_server_store_load_account_section(store, "wren", "estate", &error);
	g_assert_no_error(error);
	g_assert_true(g_variant_lookup(estate, "earned", "x", &earned));
	g_assert_cmpint(earned, ==, 20);
	profile = lf_server_store_load_account(store, "wren", &error);
	g_assert_true(g_variant_lookup(profile, "display-name", "&s", &text));
	g_assert_cmpstr(text, ==, "Wren the Second");
	/* refusals: no record, a section the server does not write, bad ids */
	g_variant_dict_init(&dict, NULL);
	g_assert_false(lf_server_store_save_account_section(store, "nobody", "estate", g_variant_dict_end(&dict), &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	g_variant_dict_init(&dict, NULL);
	g_assert_false(lf_server_store_save_account_section(store, "wren", "profile", g_variant_dict_end(&dict), &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_null(lf_server_store_load_account_section(store, "../x", "estate", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	stats = lf_server_store_load_stats(store, &error);
	g_assert_no_error(error);
	g_assert_true(g_variant_lookup(stats, "logins", "t", &logins));

	/* business and warden records: missing, written, read back */
	g_assert_null(lf_server_store_load_business(store, "b207-213-40", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "owner", "s", "wren");
	g_assert_true(lf_server_store_save_business(store, "b207-213-40", g_variant_dict_end(&dict), &error));
	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "owner", "s", "bob");
	g_assert_true(lf_server_store_save_business(store, "b207-213-40", g_variant_dict_end(&dict), &error));
	g_assert_no_error(error);
	business = lf_server_store_load_business(store, "b207-213-40", &error);
	g_assert_no_error(error);
	g_assert_true(g_variant_lookup(business, "owner", "&s", &text));
	g_assert_cmpstr(text, ==, "bob");
	g_variant_dict_init(&dict, NULL);
	g_assert_false(lf_server_store_save_business(store, "../b", g_variant_dict_end(&dict), &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_null(lf_server_store_load_wagons(store, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "next", "t", (guint64)3);
	g_assert_true(lf_server_store_save_wagons(store, g_variant_dict_end(&dict), &error));
	g_assert_no_error(error);
	wagons = lf_server_store_load_wagons(store, &error);
	g_assert_no_error(error);
	g_assert_nonnull(wagons);
}

/* M18 (U18.1): market records and the realm's market section through a
 * store */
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
	g_assert_false(lf_server_store_save_realm_section(store, "reports",
		g_variant_new_array(G_VARIANT_TYPE("{sv}"), NULL, 0), &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_false(lf_server_store_save_realm_section(store, "loot",
		g_variant_new_array(G_VARIANT_TYPE("{sv}"), NULL, 0), &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);

	/* a house record: no record yet, written, read back */
	result = lf_server_store_load_record(store, LF_SERVER_RECORD_HOUSE, "region-3", &error);
	g_assert_null(result);
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	g_variant_dict_init(&outer, NULL);
	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "id", "s", "region-3");
	g_variant_dict_insert(&dict, "region", "i", (gint32)3);
	g_variant_dict_insert_value(&outer, "house", g_variant_dict_end(&dict));
	g_assert_true(lf_server_store_save_record(store, LF_SERVER_RECORD_HOUSE, "region-3",
	                                          g_variant_dict_end(&outer), &error));
	g_assert_no_error(error);
	sections = lf_server_store_load_record(store, LF_SERVER_RECORD_HOUSE, "region-3", &error);
	g_assert_no_error(error);
	house = g_variant_lookup_value(sections, "house", G_VARIANT_TYPE_VARDICT);
	g_assert_true(g_variant_lookup(house, "region", "i", &region));
	g_assert_cmpint(region, ==, 3);
	/* an unknown section is never written unversioned */
	g_variant_dict_init(&outer, NULL);
	g_variant_dict_insert(&outer, "secret", "s", "x");
	g_assert_false(lf_server_store_save_record(store, LF_SERVER_RECORD_HOUSE, "region-3",
	                                           g_variant_dict_end(&outer), &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_null(lf_server_store_load_record(store, LF_SERVER_RECORD_DELIVERIES, "../x", &error));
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
	{
		g_autofree gchar *text = NULL;

		/* one format past the current one */
		text = g_strdup_printf("(uint32 %u, {'profile': <@a{sv} {}>}, {'profile': uint32 4})",
		                       (guint)LF_SERVER_STATE_FORMAT + 1);
		newer = g_variant_parse(G_VARIANT_TYPE(LRG_SAVE_DOCUMENT_VARIANT_TYPE), text, NULL, NULL,
		                        &error);
	}
	g_assert_no_error(error);
	result = lf_server_store_convert(LF_SERVER_RECORD_ACCOUNT, newer, NULL, &error);
	g_assert_null(result);
	g_assert_error(error, LF_ERROR, LF_ERROR_INCOMPATIBLE);
	g_clear_error(&error);

	/* a damaged v1 profile: its step fails, nothing comes back */
	damaged = (g_variant_parse(G_VARIANT_TYPE(LRG_SAVE_DOCUMENT_VARIANT_TYPE),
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
	g_autoptr(GVariant) batch = NULL;
	GVariantBuilder changes;

	store = lrg_mmo_store_new(path, &error);
	g_assert_no_error(error);
	bytes = g_variant_get_data_as_bytes(record);
	g_variant_builder_init(&changes, G_VARIANT_TYPE("a(stay)"));
	g_variant_builder_add(&changes, "(st@ay)", key, (guint64)0,
	                      g_variant_new_from_bytes(G_VARIANT_TYPE_BYTESTRING, bytes, TRUE));
	batch = g_variant_ref_sink(g_variant_builder_end(&changes));
	g_assert_true(lrg_mmo_store_commit(store, batch, &error));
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

/*
 * U17.1's record kinds: every fixture of an older section layout takes
 * its steps (field by field); the cloud fixture is current (no step).
 */
static void
test_world_records(void)
{
	g_autoptr(GVariant) stored = NULL;
	g_autoptr(GVariant) converted = NULL;
	g_autoptr(GVariant) character = NULL;
	g_autoptr(GVariant) inventory = NULL;
	g_autoptr(GVariant) equipped = NULL;
	g_autoptr(GVariant) cloud = NULL;
	g_autoptr(GVariant) slots = NULL;
	g_autoptr(GError) error = NULL;
	const gchar *text;
	guint steps;
	guint version;
	guint32 number;
	gint32 renown;

	stored = load_fixture("v3/character-v1-tamsin.gvariant");
	converted = lf_server_store_convert(LF_SERVER_RECORD_CHARACTER, stored, &steps, &error);
	g_assert_no_error(error);
	/* format 3 -> 4 (the M17 integration: U17.1 wrote format 3), then
	 * character 1 -> 2 -> 3 -> 4 (M18: the materials) -> 5 (M19: PvP) -> 6
	 * (M19: the big content) */
	g_assert_cmpuint(steps, ==, 9 + (guint)LF_SERVER_STATE_FORMAT - 7);
	{
		g_autoptr(LrgSaveDocument) moved = NULL;

		moved = lrg_save_document_new_from_variant(converted, &error);
		g_assert_no_error(error);
		g_assert_cmpuint(lrg_save_document_get_format_version(moved), ==, LF_SERVER_STATE_FORMAT);
	}
	character = section(converted, "character", &version);
	g_assert_cmpuint(version, ==, 6);
	g_assert_true(g_variant_lookup(character, "honor", "u", &number));
	g_assert_cmpuint(number, ==, 0);
	g_assert_true(g_variant_lookup(character, "name", "&s", &text));
	g_assert_cmpstr(text, ==, "Tamsin");
	g_assert_true(g_variant_lookup(character, "kills", "u", &number));
	g_assert_cmpuint(number, ==, 23);
	/* 23 kills, 2 deaths: 23 - 10 */
	g_assert_true(g_variant_lookup(character, "renown", "i", &renown));
	g_assert_cmpint(renown, ==, 13);
	equipped = g_variant_lookup_value(character, "equipped", G_VARIANT_TYPE("at"));
	g_assert_nonnull(equipped);
	g_assert_cmpuint(g_variant_n_children(equipped), ==, 0);
	inventory = section(converted, "inventory", &version);
	g_assert_cmpuint(version, ==, 1);
	/* the ledger the fourth version adds: empty, and one the ledger accepts */
	{
		g_autoptr(LfContentLedger) ledger = NULL;
		g_autoptr(GVariant) content = NULL;

		content = g_variant_lookup_value(character, "content", G_VARIANT_TYPE_VARDICT);
		g_assert_nonnull(content);
		g_clear_object(&ledger);
		ledger = lf_content_ledger_new(lf_content_catalogue_get_builtin());
		g_assert_true(lf_content_ledger_restore_state(ledger, content, &error));
		g_assert_no_error(error);
		g_assert_cmpuint(lf_content_ledger_get_points_earned(ledger), ==, 0);
		{
			g_autoptr(GPtrArray) sigils = lf_content_ledger_list_sigils(ledger);

			g_assert_cmpuint(sigils->len, ==, 0);
		}
	}
	g_clear_pointer(&stored, g_variant_unref);
	g_clear_pointer(&converted, g_variant_unref);

	/* a character of the format 3 at version 3 (U17.1's skills, the big content's ledger is
	 * missing): every document step from format 3 and the section steps v3 -> v6 (M18's
	 * materials, U19.2's PvP tally, U19.4's ledger), every other field as it was, the
	 * skills untouched */
	stored = load_fixture("v3/character-v3-brann.gvariant");
	converted = lf_server_store_convert(LF_SERVER_RECORD_CHARACTER, stored, &steps, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(steps, ==, (guint)LF_SERVER_STATE_FORMAT - 3 + 3);
	g_clear_pointer(&character, g_variant_unref);
	character = section(converted, "character", &version);
	g_assert_cmpuint(version, ==, 6);
	g_assert_true(g_variant_lookup(character, "name", "&s", &text));
	g_assert_cmpstr(text, ==, "Brann");
	g_assert_true(g_variant_lookup(character, "level", "u", &number));
	g_assert_cmpuint(number, ==, 12);
	g_assert_true(g_variant_lookup(character, "gold", "u", &number));
	g_assert_cmpuint(number, ==, 4321);
	g_assert_true(g_variant_lookup(character, "renown", "i", &renown));
	g_assert_cmpint(renown, ==, 31);
	g_clear_pointer(&equipped, g_variant_unref);
	equipped = g_variant_lookup_value(character, "equipped", G_VARIANT_TYPE("at"));
	g_assert_nonnull(equipped);
	g_assert_cmpuint(g_variant_n_children(equipped), ==, 1);
	{
		g_autoptr(GVariant) content = NULL;
		g_autoptr(GVariant) items = NULL;

		g_autoptr(GVariant) skills = NULL;
		const guint8 *values;
		gsize n;

		content = g_variant_lookup_value(character, "content", G_VARIANT_TYPE_VARDICT);
		g_assert_nonnull(content);
		g_assert_true(g_variant_is_of_type(content, G_VARIANT_TYPE_VARDICT));
		skills = g_variant_lookup_value(character, "skills", G_VARIANT_TYPE_BYTESTRING);
		g_assert_nonnull(skills);
		values = (const guint8 *)g_variant_get_fixed_array(skills, &n, 1);
		g_assert_cmpuint(n, ==, LF_WORLD_SKILLS);
		g_assert_cmpuint(values[0], ==, 30);
		g_assert_cmpuint(values[LF_SKILL_LOCKPICKING], ==, 47);
		g_assert_cmpuint(values[LF_WORLD_SKILLS - 1], ==, 39);
		g_clear_pointer(&inventory, g_variant_unref);
		inventory = section(converted, "inventory", &version);
		items = g_variant_lookup_value(inventory, "items", G_VARIANT_TYPE("a(tsyuay)"));
		g_assert_cmpuint(g_variant_n_children(items), ==, 2);
	}
	/* a record of a newer server is refused */
	{
		g_autoptr(GVariant) newer = NULL;
		g_autoptr(GVariant) refused = NULL;

		newer = g_variant_parse(G_VARIANT_TYPE(LRG_SAVE_DOCUMENT_VARIANT_TYPE),
			"(uint32 3, {'character': <@a{sv} {}>}, {'character': uint32 7})", NULL, NULL, &error);
		g_assert_no_error(error);
		refused = lf_server_store_convert(LF_SERVER_RECORD_CHARACTER, newer, &steps, &error);
		g_assert_null(refused);
		g_assert_error(error, LF_ERROR, LF_ERROR_INCOMPATIBLE);
		g_clear_error(&error);
	}
	g_clear_pointer(&stored, g_variant_unref);
	g_clear_pointer(&converted, g_variant_unref);
	g_clear_pointer(&character, g_variant_unref);
	g_clear_pointer(&equipped, g_variant_unref);

	/* character v2 -> v3 -> v4: the skills, then the empty ledger, everything else kept */
	stored = load_fixture("v3/character-v2-ilse.gvariant");
	converted = lf_server_store_convert(LF_SERVER_RECORD_CHARACTER, stored, &steps, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(steps, ==, 8 + (guint)LF_SERVER_STATE_FORMAT - 7);
	g_clear_pointer(&character, g_variant_unref);
	character = section(converted, "character", &version);
	g_assert_cmpuint(version, ==, 6);
	{
		g_autoptr(GVariant) content = NULL;

		content = g_variant_lookup_value(character, "content", G_VARIANT_TYPE_VARDICT);
		g_assert_nonnull(content);
	}
	g_assert_true(g_variant_lookup(character, "name", "&s", &text));
	g_assert_cmpstr(text, ==, "Ilse");
	g_assert_true(g_variant_lookup(character, "renown", "i", &renown));
	g_assert_cmpint(renown, ==, 41);
	g_assert_true(g_variant_lookup(character, "gold", "u", &number));
	g_assert_cmpuint(number, ==, 870);
	equipped = g_variant_lookup_value(character, "equipped", G_VARIANT_TYPE("at"));
	g_assert_cmpuint(g_variant_n_children(equipped), ==, 1);
	{
		g_autoptr(GVariant) skills = NULL;
		const guint8 *values;
		gsize n;
		gsize i;

		skills = g_variant_lookup_value(character, "skills", G_VARIANT_TYPE_BYTESTRING);
		g_assert_nonnull(skills);
		values = (const guint8 *)g_variant_get_fixed_array(skills, &n, 1);
		g_assert_cmpuint(n, ==, LF_WORLD_SKILLS);
		for (i = 0; i < n; i++)
			g_assert_cmpuint(values[i], ==, LF_SERVER_CHARACTER_DEFAULT_SKILL);
	}
	g_clear_pointer(&stored, g_variant_unref);
	g_clear_pointer(&converted, g_variant_unref);
	g_clear_pointer(&character, g_variant_unref);
	g_clear_pointer(&equipped, g_variant_unref);

	/* U19.2: a format 3 character of section v3 takes every document step
	 * from format 3, M18's materials (v3 -> v4), the PvP step (v4 -> v5)
	 * and the big content's ledger (v5 -> v6), every v3 field kept */
	stored = load_fixture("v3/character-v3-brannoc.gvariant");
	converted = lf_server_store_convert(LF_SERVER_RECORD_CHARACTER, stored, &steps, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(steps, ==, (guint)LF_SERVER_STATE_FORMAT - 3 + 3);
	g_clear_pointer(&character, g_variant_unref);
	character = section(converted, "character", &version);
	g_assert_cmpuint(version, ==, 6);
	g_assert_true(g_variant_lookup(character, "name", "&s", &text));
	g_assert_cmpstr(text, ==, "Brannoc");
	g_assert_true(g_variant_lookup(character, "level", "u", &number));
	g_assert_cmpuint(number, ==, 12);
	g_assert_true(g_variant_lookup(character, "gold", "u", &number));
	g_assert_cmpuint(number, ==, 4321);
	g_assert_true(g_variant_lookup(character, "renown", "i", &renown));
	g_assert_cmpint(renown, ==, 57);
	equipped = g_variant_lookup_value(character, "equipped", G_VARIANT_TYPE("at"));
	g_assert_cmpuint(g_variant_n_children(equipped), ==, 1);
	{
		static const gchar *const zeroes[] = { "honor", "pvp-kills", "pvp-deaths", "duels-won", "duels-lost",
		                                        "matches-won", "matches-lost", "matches-drawn", NULL };
		g_autoptr(GVariant) titles = NULL;
		g_autoptr(GVariant) skills = NULL;
		const guint8 *values;
		gsize n;
		guint i;

		for (i = 0; zeroes[i] != NULL; i++) {
			g_assert_true(g_variant_lookup(character, zeroes[i], "u", &number));
			g_assert_cmpuint(number, ==, 0);
		}
		titles = g_variant_lookup_value(character, "titles", G_VARIANT_TYPE_STRING_ARRAY);
		g_assert_nonnull(titles);
		g_assert_cmpuint(g_variant_n_children(titles), ==, 0);
		skills = g_variant_lookup_value(character, "skills", G_VARIANT_TYPE_BYTESTRING);
		g_assert_nonnull(skills);
		values = (const guint8 *)g_variant_get_fixed_array(skills, &n, 1);
		g_assert_cmpuint(n, ==, LF_WORLD_SKILLS);
		g_assert_cmpuint(values[0], ==, 20);
		g_assert_cmpuint(values[34], ==, 54);
	}
	g_clear_pointer(&stored, g_variant_unref);
	g_clear_pointer(&converted, g_variant_unref);

	/* M19 integration: a v5 character (M18's materials, U19.2's PvP tally,
	 * no big content ledger) of format 9 takes U19.4's step alone and keeps
	 * its materials and tally */
	stored = load_fixture("v9/character-v5-corvin.gvariant");
	converted = lf_server_store_convert(LF_SERVER_RECORD_CHARACTER, stored, &steps, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(steps, ==, (guint)LF_SERVER_STATE_FORMAT - 9 + 1);
	g_clear_pointer(&character, g_variant_unref);
	character = section(converted, "character", &version);
	g_assert_cmpuint(version, ==, 6);
	g_assert_true(g_variant_lookup(character, "name", "&s", &text));
	g_assert_cmpstr(text, ==, "Corvin");
	g_assert_true(g_variant_lookup(character, "honor", "u", &number));
	g_assert_cmpuint(number, ==, 140);
	{
		g_autoptr(GVariant) materials = NULL;
		g_autoptr(GVariant) titles = NULL;
		g_autoptr(GVariant) content = NULL;
		g_autoptr(LfContentLedger) ledger = NULL;
		gint64 count;

		materials = g_variant_lookup_value(character, "materials", G_VARIANT_TYPE("a{sx}"));
		g_assert_true(g_variant_lookup(materials, "m-iron-1", "x", &count));
		g_assert_cmpint(count, ==, 5);
		titles = g_variant_lookup_value(character, "titles", G_VARIANT_TYPE_STRING_ARRAY);
		g_assert_cmpuint(g_variant_n_children(titles), ==, 1);
		content = g_variant_lookup_value(character, "content", G_VARIANT_TYPE_VARDICT);
		g_assert_nonnull(content);
		g_clear_object(&ledger);
		ledger = lf_content_ledger_new(lf_content_catalogue_get_builtin());
		g_assert_true(lf_content_ledger_restore_state(ledger, content, &error));
		g_assert_no_error(error);
		g_assert_cmpuint(lf_content_ledger_get_points_earned(ledger), ==, 0);
	}
	g_clear_pointer(&stored, g_variant_unref);
	g_clear_pointer(&converted, g_variant_unref);

	/* M19 integration: a v4 character (M18's materials, no PvP tally) of
	 * format 8 takes the PvP step and the big content's, keeps its materials */
	stored = load_fixture("v8/character-v4-maren.gvariant");
	converted = lf_server_store_convert(LF_SERVER_RECORD_CHARACTER, stored, &steps, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(steps, ==, (guint)LF_SERVER_STATE_FORMAT - 8 + 2);
	g_clear_pointer(&character, g_variant_unref);
	character = section(converted, "character", &version);
	g_assert_cmpuint(version, ==, 6);
	g_assert_true(g_variant_lookup(character, "name", "&s", &text));
	g_assert_cmpstr(text, ==, "Maren");
	g_assert_true(g_variant_lookup(character, "gold", "u", &number));
	g_assert_cmpuint(number, ==, 812);
	{
		g_autoptr(GVariant) materials = NULL;
		g_autoptr(GVariant) titles = NULL;
		gboolean imported;
		gint64 count;

		materials = g_variant_lookup_value(character, "materials", G_VARIANT_TYPE("a{sx}"));
		g_assert_nonnull(materials);
		g_assert_true(g_variant_lookup(materials, "m-iron-1", "x", &count));
		g_assert_cmpint(count, ==, 14);
		g_assert_true(g_variant_lookup(character, "crafts-imported", "b", &imported));
		g_assert_true(imported);
		g_assert_true(g_variant_lookup(character, "honor", "u", &number));
		g_assert_cmpuint(number, ==, 0);
		g_assert_true(g_variant_lookup(character, "duels-won", "u", &number));
		g_assert_cmpuint(number, ==, 0);
		titles = g_variant_lookup_value(character, "titles", G_VARIANT_TYPE_STRING_ARRAY);
		g_assert_nonnull(titles);
		g_assert_cmpuint(g_variant_n_children(titles), ==, 0);
	}
	g_clear_pointer(&stored, g_variant_unref);
	g_clear_pointer(&converted, g_variant_unref);

	/* a v3 character that is no dictionary is refused */
	stored = g_variant_parse(G_VARIANT_TYPE(LRG_SAVE_DOCUMENT_VARIANT_TYPE),
		"(uint32 3, {'character': <'broken'>}, {'character': uint32 3})", NULL, NULL, &error);
	g_assert_no_error(error);
	converted = lf_server_store_convert(LF_SERVER_RECORD_CHARACTER, stored, &steps, &error);
	g_assert_null(converted);
	g_assert_nonnull(error);
	g_clear_error(&error);
	g_clear_pointer(&stored, g_variant_unref);

	/* U19.2: the "pvp" record's season v1 -> v2 (the deserters and the
	 * duel blocks), every v1 field kept */
	stored = load_fixture("v9/pvp-v1.gvariant");
	converted = lf_server_store_convert(LF_SERVER_RECORD_PVP, stored, &steps, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(steps, ==, (guint)LF_SERVER_STATE_FORMAT - 9 + 1);
	{
		g_autoptr(GVariant) season = NULL;
		g_autoptr(GVariant) history = NULL;
		g_autoptr(GVariant) deserters = NULL;
		g_autoptr(GVariant) blocks = NULL;
		guint64 next;
		gint64 ends;

		season = section(converted, "season", &version);
		g_assert_cmpuint(version, ==, 2);
		g_assert_true(g_variant_lookup(season, "number", "u", &number));
		g_assert_cmpuint(number, ==, 4);
		g_assert_true(g_variant_lookup(season, "ends", "x", &ends));
		g_assert_cmpint(ends, ==, 1782419200);
		g_assert_true(g_variant_lookup(season, "next-match", "t", &next));
		g_assert_cmpuint(next, ==, 77);
		history = g_variant_lookup_value(season, "history", G_VARIANT_TYPE("aa{sv}"));
		g_assert_cmpuint(g_variant_n_children(history), ==, 1);
		deserters = g_variant_lookup_value(season, "deserters", G_VARIANT_TYPE("a(sx)"));
		g_assert_nonnull(deserters);
		g_assert_cmpuint(g_variant_n_children(deserters), ==, 0);
		blocks = g_variant_lookup_value(season, "duel-blocks", G_VARIANT_TYPE_STRING_ARRAY);
		g_assert_nonnull(blocks);
		g_assert_cmpuint(g_variant_n_children(blocks), ==, 0);
	}
	g_clear_pointer(&stored, g_variant_unref);
	g_clear_pointer(&converted, g_variant_unref);

	/* character v3 -> v4 (M18 integration): no materials, not imported,
	 * everything else kept; a format 7 record, then M19's v4 -> v5 (the
	 * PvP tally) and v5 -> v6 (the big content's ledger) */
	stored = load_fixture("v7/character-v3-oswin.gvariant");
	converted = lf_server_store_convert(LF_SERVER_RECORD_CHARACTER, stored, &steps, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(steps, ==, 3 + (guint)LF_SERVER_STATE_FORMAT - 7);
	g_clear_pointer(&character, g_variant_unref);
	character = section(converted, "character", &version);
	g_assert_cmpuint(version, ==, 6);
	g_assert_true(g_variant_lookup(character, "name", "&s", &text));
	g_assert_cmpstr(text, ==, "Oswin");
	g_assert_true(g_variant_lookup(character, "gold", "u", &number));
	g_assert_cmpuint(number, ==, 450);
	{
		g_autoptr(GVariant) skills = NULL;
		g_autoptr(GVariant) materials = NULL;
		gboolean imported;
		const guint8 *values;
		gsize n;

		skills = g_variant_lookup_value(character, "skills", G_VARIANT_TYPE_BYTESTRING);
		values = (const guint8 *)g_variant_get_fixed_array(skills, &n, 1);
		g_assert_cmpuint(n, ==, LF_WORLD_SKILLS);
		g_assert_cmpuint(values[0], ==, 20);
		g_assert_cmpuint(values[34], ==, 54);
		materials = g_variant_lookup_value(character, "materials", G_VARIANT_TYPE("a{sx}"));
		g_assert_nonnull(materials);
		g_assert_cmpuint(g_variant_n_children(materials), ==, 0);
		g_assert_true(g_variant_lookup(character, "crafts-imported", "b", &imported));
		g_assert_false(imported);
		g_assert_true(g_variant_lookup(character, "imported", "b", &imported));
		g_assert_true(imported);
	}
	g_clear_pointer(&inventory, g_variant_unref);
	inventory = section(converted, "inventory", &version);
	g_assert_cmpuint(version, ==, 1);
	g_clear_pointer(&stored, g_variant_unref);
	g_clear_pointer(&converted, g_variant_unref);

	/* memory v1 -> v2 -> v3: each door keeps its state and takes the
	 * plan's lock; no foe has a remembered place (U17.5) */
	stored = load_fixture("v3/room-v1-crypt.gvariant");
	converted = lf_server_store_convert(LF_SERVER_RECORD_ROOM, stored, &steps, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(steps, ==, 6 + (guint)LF_SERVER_STATE_FORMAT - 7);
	{
		g_autoptr(GVariant) memory = NULL;
		g_autoptr(GVariant) doors = NULL;
		g_autoptr(GVariant) foes = NULL;
		guint32 id;
		gboolean open;
		guint32 lock;

		memory = section(converted, "memory", &version);
		g_assert_cmpuint(version, ==, 3);
		{
			g_autoptr(GVariant) places = NULL;

			places = g_variant_lookup_value(memory, "places", G_VARIANT_TYPE("a(uddddu)"));
			g_assert_nonnull(places);
			g_assert_cmpuint(g_variant_n_children(places), ==, 0);
		}
		doors = g_variant_lookup_value(memory, "doors", G_VARIANT_TYPE("a(ubu)"));
		g_assert_nonnull(doors);
		g_assert_cmpuint(g_variant_n_children(doors), ==, 2);
		g_variant_get_child(doors, 0, "(ubu)", &id, &open, &lock);
		g_assert_cmpuint(id, ==, 20);
		g_assert_true(open);
		g_assert_cmpuint(lock, ==, LF_SERVER_MEMORY_PLAN_LOCK);
		g_variant_get_child(doors, 1, "(ubu)", &id, &open, &lock);
		g_assert_cmpuint(id, ==, 21);
		g_assert_false(open);
		g_assert_cmpuint(lock, ==, LF_SERVER_MEMORY_PLAN_LOCK);
		foes = g_variant_lookup_value(memory, "foes", NULL);
		g_assert_cmpuint(g_variant_n_children(foes), ==, 1);
	}
	g_clear_pointer(&stored, g_variant_unref);
	g_clear_pointer(&converted, g_variant_unref);

	/* memory v2 -> v3 (U17.5): one step; foes, doors with their locks and
	 * containers kept field by field, the places empty */
	stored = load_fixture("v3/room-v2-hold.gvariant");
	converted = lf_server_store_convert(LF_SERVER_RECORD_ROOM, stored, &steps, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(steps, ==, 5 + (guint)LF_SERVER_STATE_FORMAT - 7);
	{
		g_autoptr(GVariant) memory = NULL;
		g_autoptr(GVariant) doors = NULL;
		g_autoptr(GVariant) foes = NULL;
		g_autoptr(GVariant) places = NULL;
		g_autoptr(GVariant) items = NULL;
		const gchar *key;
		guint32 id;
		gboolean open;
		gboolean alive;
		guint32 lock;
		guint32 health;
		guint32 gold;
		gint64 respawn;

		memory = section(converted, "memory", &version);
		g_assert_cmpuint(version, ==, 3);
		g_assert_true(g_variant_lookup(memory, "key", "&s", &key));
		g_assert_cmpstr(key, ==, "dungeon:109,158");
		places = g_variant_lookup_value(memory, "places", G_VARIANT_TYPE("a(uddddu)"));
		g_assert_nonnull(places);
		g_assert_cmpuint(g_variant_n_children(places), ==, 0);
		foes = g_variant_lookup_value(memory, "foes", G_VARIANT_TYPE("a(ubuxua(tsyuay))"));
		g_assert_cmpuint(g_variant_n_children(foes), ==, 2);
		g_variant_get_child(foes, 0, "(ubuxu@a(tsyuay))", &id, &alive, &health, &respawn, &gold, &items);
		g_assert_cmpuint(id, ==, 10);
		g_assert_true(alive);
		g_assert_cmpuint(health, ==, 9);
		g_clear_pointer(&items, g_variant_unref);
		g_variant_get_child(foes, 1, "(ubuxu@a(tsyuay))", &id, &alive, &health, &respawn, &gold, &items);
		g_assert_cmpuint(id, ==, 11);
		g_assert_false(alive);
		g_assert_cmpuint(gold, ==, 4);
		doors = g_variant_lookup_value(memory, "doors", G_VARIANT_TYPE("a(ubu)"));
		g_assert_cmpuint(g_variant_n_children(doors), ==, 2);
		g_variant_get_child(doors, 0, "(ubu)", &id, &open, &lock);
		g_assert_cmpuint(id, ==, 20);
		g_assert_true(open);
		g_assert_cmpuint(lock, ==, 0);
		g_variant_get_child(doors, 1, "(ubu)", &id, &open, &lock);
		g_assert_cmpuint(id, ==, 21);
		g_assert_false(open);
		g_assert_cmpuint(lock, ==, 3);
	}
	g_clear_pointer(&stored, g_variant_unref);
	g_clear_pointer(&converted, g_variant_unref);

	/* clock v1 -> v2: no weather on record yet */
	stored = load_fixture("v3/world-v1.gvariant");
	converted = lf_server_store_convert(LF_SERVER_RECORD_WORLD, stored, &steps, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(steps, ==, 5 + (guint)LF_SERVER_STATE_FORMAT - 7);
	{
		g_autoptr(GVariant) clock = NULL;
		g_autoptr(GVariant) receipts = NULL;
		g_autoptr(GVariant) weather = NULL;
		guint64 seconds;
		gint64 day;

		clock = section(converted, "clock", &version);
		g_assert_cmpuint(version, ==, 2);
		g_assert_true(g_variant_lookup(clock, "seconds", "t", &seconds));
		g_assert_cmpuint(seconds, ==, G_GUINT64_CONSTANT(12597431400));
		g_assert_true(g_variant_lookup(clock, "weather-day", "x", &day));
		g_assert_cmpint(day, ==, -1);
		weather = g_variant_lookup_value(clock, "weather", G_VARIANT_TYPE_BYTESTRING);
		g_assert_nonnull(weather);
		g_assert_cmpuint(g_variant_get_size(weather), ==, 0);
		receipts = section(converted, "receipts", &version);
		g_assert_cmpuint(version, ==, 1);
		g_assert_true(g_variant_lookup(receipts, "serial", "t", &seconds));
		g_assert_cmpuint(seconds, ==, 77);
	}
	g_clear_pointer(&stored, g_variant_unref);
	g_clear_pointer(&converted, g_variant_unref);

	/* cloud v1 -> v2: the inline save stays where it is, marked so */
	stored = load_fixture("v3/cloud-v1-wren.gvariant");
	converted = lf_server_store_convert(LF_SERVER_RECORD_CLOUD, stored, &steps, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(steps, ==, 5 + (guint)LF_SERVER_STATE_FORMAT - 7);
	cloud = section(converted, "cloud", &version);
	g_assert_cmpuint(version, ==, 2);
	slots = g_variant_lookup_value(cloud, "slots", G_VARIANT_TYPE("aa{sv}"));
	g_assert_cmpuint(g_variant_n_children(slots), ==, 1);
	{
		g_autoptr(GVariant) slot = NULL;
		g_autoptr(GVariant) data = NULL;
		guint64 generation;

		slot = g_variant_get_child_value(slots, 0);
		g_assert_true(g_variant_lookup(slot, "slot", "&s", &text));
		g_assert_cmpstr(text, ==, "before-the-hold");
		g_assert_true(g_variant_lookup(slot, "parts", "u", &number));
		g_assert_cmpuint(number, ==, 0);
		g_assert_true(g_variant_lookup(slot, "generation", "t", &generation));
		g_assert_cmpuint(generation, ==, 0);
		g_assert_true(g_variant_lookup(slot, "size", "u", &number));
		g_assert_cmpuint(number, ==, 0);
		data = g_variant_lookup_value(slot, "data", G_VARIANT_TYPE_BYTESTRING);
		g_assert_nonnull(data);
	}
	g_clear_pointer(&stored, g_variant_unref);
	g_clear_pointer(&converted, g_variant_unref);

	/* U19.1: the finder record, new at format 3: read as it is, field by field */
	{
		g_autoptr(GVariant) queue = NULL;
		g_autoptr(GVariant) instances = NULL;
		g_autoptr(GVariant) completions = NULL;
		g_autoptr(GVariant) tickets = NULL;
		g_autoptr(GVariant) table = NULL;
		g_autoptr(GVariant) entries = NULL;
		const gchar *mode;
		gint64 age;
		guint64 next_id;
		guint64 formed;

		stored = load_fixture("v8/finder-realm.gvariant");
		converted = lf_server_store_convert(LF_SERVER_RECORD_FINDER, stored, &steps, &error);
		g_assert_no_error(error);
		g_assert_cmpuint(steps, ==, (guint)LF_SERVER_STATE_FORMAT - 8);
		queue = section(converted, "queue", &version);
		g_assert_cmpuint(version, ==, 1);
		tickets = g_variant_lookup_value(queue, "tickets", G_VARIANT_TYPE("a(sxa(suu))"));
		g_assert_cmpuint(g_variant_n_children(tickets), ==, 1);
		g_variant_get_child(tickets, 0, "(&sx@a(suu))", &mode, &age, NULL);
		g_assert_cmpstr(mode, ==, "dungeon-101-200");
		g_assert_cmpint(age, ==, 20000000);
		instances = section(converted, "instances", &version);
		g_assert_cmpuint(version, ==, 1);
		table = g_variant_lookup_value(instances, "table", G_VARIANT_TYPE("(ta(tsuxas))"));
		g_variant_get(table, "(t@a(tsuxas))", &next_id, &entries);
		g_assert_cmpuint(next_id, ==, 8);
		g_assert_cmpuint(g_variant_n_children(entries), ==, 1);
		completions = section(converted, "completions", &version);
		g_assert_cmpuint(version, ==, 1);
		g_assert_true(g_variant_lookup(completions, "formed", "t", &formed));
		g_assert_cmpuint(formed, ==, 5);
		g_clear_pointer(&stored, g_variant_unref);
		g_clear_pointer(&converted, g_variant_unref);

		/* a finder record older than its kind (format 8) is refused */
		stored = g_variant_parse(G_VARIANT_TYPE(LRG_SAVE_DOCUMENT_VARIANT_TYPE),
			"(uint32 7, {'queue': <@a{sv} {}>}, {'queue': uint32 1})", NULL, NULL, &error);
		g_assert_no_error(error);
		converted = lf_server_store_convert(LF_SERVER_RECORD_FINDER, stored, &steps, &error);
		g_assert_null(converted);
		g_assert_nonnull(error);
		g_clear_error(&error);
		g_clear_pointer(&stored, g_variant_unref);

		/* a finder record of a newer server is refused */
		stored = g_variant_parse(G_VARIANT_TYPE(LRG_SAVE_DOCUMENT_VARIANT_TYPE),
			"(uint32 8, {'queue': <@a{sv} {}>}, {'queue': uint32 2})", NULL, NULL, &error);
		g_assert_no_error(error);
		converted = lf_server_store_convert(LF_SERVER_RECORD_FINDER, stored, &steps, &error);
		g_assert_null(converted);
		g_assert_error(error, LF_ERROR, LF_ERROR_INCOMPATIBLE);
		g_clear_error(&error);
		g_clear_pointer(&stored, g_variant_unref);
	}

	/* a cloud record of a newer server is refused */
	stored = g_variant_parse(G_VARIANT_TYPE(LRG_SAVE_DOCUMENT_VARIANT_TYPE),
		"(uint32 3, {'cloud': <@a{sv} {}>}, {'cloud': uint32 3})", NULL, NULL, &error);
	g_assert_no_error(error);
	converted = lf_server_store_convert(LF_SERVER_RECORD_CLOUD, stored, &steps, &error);
	g_assert_null(converted);
	g_assert_error(error, LF_ERROR, LF_ERROR_INCOMPATIBLE);
}

/*
 * The gaps unit: the character record's new "progress" section (v1, the
 * skill uses the realm tallies).  A record written without it (every
 * character before the gaps unit) loads as before and has none; one
 * written with it keeps it.
 */
static void
test_character_progress(void)
{
	g_autoptr(LfServerStore) store = NULL;
	g_autoptr(GVariant) loaded = NULL;
	g_autoptr(GVariant) progress = NULL;
	g_autoptr(GVariant) uses = NULL;
	g_autoptr(GVariant) character = NULL;
	g_autoptr(GError) error = NULL;
	guint16 tally[LF_WORLD_SKILLS];
	GVariantDict sections;
	GVariantDict dict;
	const gchar *text;
	guint i;

	store = lf_server_store_new(":memory:", &error);
	g_assert_no_error(error);

	/* --- an old record: the character section only --- */
	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "name", "s", "Odric");
	g_variant_dict_init(&sections, NULL);
	g_variant_dict_insert_value(&sections, "character", g_variant_dict_end(&dict));
	g_assert_true(lf_server_store_save_record(store, LF_SERVER_RECORD_CHARACTER, "odric",
	                                          g_variant_dict_end(&sections), &error));
	g_assert_no_error(error);
	loaded = lf_server_store_load_record(store, LF_SERVER_RECORD_CHARACTER, "odric", &error);
	g_assert_no_error(error);
	character = g_variant_lookup_value(loaded, "character", G_VARIANT_TYPE_VARDICT);
	g_assert_true(g_variant_lookup(character, "name", "&s", &text));
	g_assert_cmpstr(text, ==, "Odric");
	progress = g_variant_lookup_value(loaded, "progress", G_VARIANT_TYPE_VARDICT);
	g_assert_null(progress);
	g_clear_pointer(&loaded, g_variant_unref);

	/* --- with the progress: kept --- */
	for (i = 0; i < LF_WORLD_SKILLS; i++)
		tally[i] = (guint16)(i * 3);
	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert_value(&dict, "skill-uses",
	                            g_variant_new_fixed_array(G_VARIANT_TYPE_UINT16, tally, LF_WORLD_SKILLS,
	                                                      sizeof(guint16)));
	g_variant_dict_init(&sections, NULL);
	g_variant_dict_insert_value(&sections, "progress", g_variant_dict_end(&dict));
	g_assert_true(lf_server_store_save_record(store, LF_SERVER_RECORD_CHARACTER, "odric",
	                                          g_variant_dict_end(&sections), &error));
	g_assert_no_error(error);
	loaded = lf_server_store_load_record(store, LF_SERVER_RECORD_CHARACTER, "odric", &error);
	g_assert_no_error(error);
	progress = g_variant_lookup_value(loaded, "progress", G_VARIANT_TYPE_VARDICT);
	g_assert_nonnull(progress);
	uses = g_variant_lookup_value(progress, "skill-uses", G_VARIANT_TYPE("aq"));
	g_assert_nonnull(uses);
	g_assert_cmpuint(g_variant_n_children(uses), ==, LF_WORLD_SKILLS);
	g_assert_cmpuint(((const guint16 *)g_variant_get_data(uses))[7], ==, 21);
}

/* the gaps unit: format 9 -> 10, the empty index of display names */
static void
test_realm_v9(void)
{
	g_autoptr(GVariant) stored = NULL;
	g_autoptr(GVariant) converted = NULL;
	g_autoptr(GVariant) realm = NULL;
	g_autoptr(GVariant) names = NULL;
	g_autoptr(GVariant) owners = NULL;
	g_autoptr(GVariant) estate = NULL;
	g_autoptr(GVariant) crafting = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree const gchar **pending = NULL;
	guint64 next;
	guint64 week;
	guint steps;
	guint version;

	stored = load_fixture("v9/realm.gvariant");
	converted = lf_server_store_convert(LF_SERVER_RECORD_REALM, stored, &steps, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(steps, ==, (guint)LF_SERVER_STATE_FORMAT - 9);
	realm = section(converted, "realm", NULL);
	g_assert_true(g_variant_lookup(realm, "next-entity", "t", &next));
	g_assert_cmpuint(next, ==, 9001);
	estate = section(converted, "estate", NULL);
	g_assert_true(g_variant_lookup(estate, "week", "t", &week));
	g_assert_cmpuint(week, ==, 6);
	crafting = section(converted, "crafting", NULL);
	g_assert_true(g_variant_lookup(crafting, "pending", "^a&s", &pending));
	g_assert_cmpstr(pending[0], ==, "wren");
	names = section(converted, "names", &version);
	g_assert_cmpuint(version, ==, 1);
	owners = g_variant_lookup_value(names, "owners", G_VARIANT_TYPE("a{ss}"));
	g_assert_nonnull(owners);
	g_assert_cmpuint(g_variant_n_children(owners), ==, 0);
}

/*
 * The gaps unit G5: the character record's new "spirit" section (v1, the
 * realm's WoW style death).  The hand-written format 9 record without it
 * (the layout before) converts with no step and has none; the one with a
 * ghost's section keeps every field; a spirit section from the future is
 * refused.
 */
static void
test_character_spirit(void)
{
	g_autoptr(GVariant) old = NULL;
	g_autoptr(GVariant) ghost = NULL;
	g_autoptr(GVariant) converted = NULL;
	g_autoptr(GVariant) spirit = NULL;
	g_autoptr(GVariant) character = NULL;
	g_autoptr(GVariant) future = NULL;
	g_autoptr(LrgSaveDocument) document = NULL;
	g_autoptr(GError) error = NULL;
	const gchar *text;
	gdouble x;
	gdouble y;
	gdouble z;
	guint32 serial;
	guint version;
	guint steps;

	/* --- before the section: only the document steps since format 9 (none for the section), no death --- */
	old = load_fixture("v9/character-v6-sela.gvariant");
	converted = lf_server_store_convert(LF_SERVER_RECORD_CHARACTER, old, &steps, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(steps, ==, (guint)LF_SERVER_STATE_FORMAT - 9);
	character = section(converted, "character", &version);
	g_assert_cmpuint(version, ==, 6);
	g_assert_true(g_variant_lookup(character, "name", "&s", &text));
	g_assert_cmpstr(text, ==, "Sela");
	document = lrg_save_document_new_from_variant(converted, &error);
	g_assert_no_error(error);
	g_assert_false(lrg_save_document_has_section(document, "spirit"));
	g_clear_pointer(&converted, g_variant_unref);

	/* --- a ghost's section: every field kept --- */
	ghost = load_fixture("v9/character-v6-wren-ghost.gvariant");
	converted = lf_server_store_convert(LF_SERVER_RECORD_CHARACTER, ghost, &steps, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(steps, ==, (guint)LF_SERVER_STATE_FORMAT - 9);
	spirit = section(converted, "spirit", &version);
	g_assert_cmpuint(version, ==, 1);
	g_assert_true(g_variant_lookup(spirit, "state", "&s", &text));
	g_assert_cmpstr(text, ==, "ghost");
	g_assert_true(g_variant_lookup(spirit, "serial", "u", &serial));
	g_assert_cmpuint(serial, ==, 3);
	g_assert_true(g_variant_lookup(spirit, "corpse", "(&sddd)", &text, &x, &y, &z));
	g_assert_cmpstr(text, ==, "dungeon:101,200");
	g_assert_cmpfloat(x, ==, 4.0);
	g_assert_true(g_variant_lookup(spirit, "home-kind", "&s", &text));
	g_assert_cmpstr(text, ==, "stone");
	g_assert_true(g_variant_lookup(spirit, "risen", "&s", &text));
	g_assert_true(g_str_has_prefix(text, "risen;serial=2;"));

	/* --- a section from the future --- */
	future = g_variant_parse(G_VARIANT_TYPE(LRG_SAVE_DOCUMENT_VARIANT_TYPE),
	                         "(uint32 9, {'spirit': <@a{sv} {}>}, {'spirit': uint32 2})", NULL, NULL, &error);
	g_assert_no_error(error);
	g_assert_null(lf_server_store_convert(LF_SERVER_RECORD_CHARACTER, future, NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INCOMPATIBLE);
}

/* the gaps unit (G4): a character record with a bank vault (v1) keeps it
 * through the character's own steps */
static void
test_character_vault(void)
{
	g_autoptr(GVariant) stored = NULL;
	g_autoptr(GVariant) converted = NULL;
	g_autoptr(GVariant) vault = NULL;
	g_autoptr(GVariant) items = NULL;
	g_autoptr(GVariant) done = NULL;
	g_autoptr(GError) error = NULL;
	const gchar *name;
	guint64 id;
	guint steps;
	guint version;

	stored = load_fixture("v9/character-v5-vault.gvariant");
	converted = lf_server_store_convert(LF_SERVER_RECORD_CHARACTER, stored, &steps, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(steps, ==, (guint)LF_SERVER_STATE_FORMAT - 9 + 1);
	vault = section(converted, "vault", &version);
	g_assert_cmpuint(version, ==, 1);
	items = g_variant_lookup_value(vault, "items", G_VARIANT_TYPE("a(tsyuay)"));
	g_assert_cmpuint(g_variant_n_children(items), ==, 1);
	g_variant_get_child(items, 0, "(t&syu@ay)", &id, &name, NULL, NULL, NULL);
	g_assert_cmpuint(id, ==, 31);
	g_assert_cmpstr(name, ==, "Silver Dagger");
	done = g_variant_lookup_value(vault, "done", G_VARIANT_TYPE_STRING_ARRAY);
	g_assert_cmpuint(g_variant_n_children(done), ==, 2);
}

/*
 * The gaps pass G1: the character record's new "ship" section (v1: the
 * game's owned ship, brought once).  The hand-written record of Odra
 * (tests/fixtures/server/v9/character-ship-odra.gvariant, format 9)
 * converts through the document steps since format 9 only (none for the
 * section) and keeps its ship; a newer ship section is refused.
 */
static void
test_character_ship(void)
{
	g_autoptr(GVariant) stored = NULL;
	g_autoptr(GVariant) converted = NULL;
	g_autoptr(GVariant) ship = NULL;
	g_autoptr(GVariant) newer = NULL;
	g_autoptr(GVariant) refused = NULL;
	g_autoptr(GError) error = NULL;
	gboolean owned;
	gint64 imported;
	guint version;
	guint steps;

	stored = load_fixture("v9/character-ship-odra.gvariant");
	converted = lf_server_store_convert(LF_SERVER_RECORD_CHARACTER, stored, &steps, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(steps, ==, (guint)LF_SERVER_STATE_FORMAT - 9);
	ship = section(converted, "ship", &version);
	g_assert_cmpuint(version, ==, 1);
	g_assert_true(g_variant_lookup(ship, "owned", "b", &owned));
	g_assert_true(owned);
	g_assert_true(g_variant_lookup(ship, "imported", "x", &imported));
	g_assert_cmpint(imported, ==, 1791000000);
	newer = g_variant_parse(G_VARIANT_TYPE(LRG_SAVE_DOCUMENT_VARIANT_TYPE),
		"(uint32 9, {'ship': <@a{sv} {}>}, {'ship': uint32 2})", NULL, NULL, &error);
	g_assert_no_error(error);
	refused = lf_server_store_convert(LF_SERVER_RECORD_CHARACTER, newer, &steps, &error);
	g_assert_null(refused);
	g_assert_error(error, LF_ERROR, LF_ERROR_INCOMPATIBLE);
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
	g_test_add_func("/online/store/account-v4", test_account_v4);
	g_test_add_func("/online/store/report-record", test_report_record);
	g_test_add_func("/online/store/groups-v3", test_groups_v3);
	g_test_add_func("/online/store/sections", test_store_sections);
	g_test_add_func("/online/store/realm", test_realm);
	g_test_add_func("/online/store/realm-v4", test_realm_v4);
	g_test_add_func("/online/store/market-records", test_market_records);
	g_test_add_func("/online/store/market-store", test_market_store);
	g_test_add_func("/online/store/realm-v5", test_realm_v5);
	g_test_add_func("/online/store/crafting-records", test_crafting_records);
	g_test_add_func("/online/store/estate-v6", test_estate_v6);
	g_test_add_func("/online/store/account-v7", test_account_v7);
	g_test_add_func("/online/store/estate-records", test_estate_records);
	g_test_add_func("/online/store/estate-sections", test_store_estate);
	g_test_add_func("/online/store/refused", test_refused);
	g_test_add_func("/online/store/converts-on-read", test_store_converts);
	g_test_add_func("/online/store/new-realm", test_store_new_realm);
	g_test_add_func("/online/config", test_config);
	g_test_add_func("/online/store/world-records", test_world_records);
	g_test_add_func("/online/store/character-progress", test_character_progress);
	g_test_add_func("/online/store/character-spirit", test_character_spirit);
	g_test_add_func("/online/store/character-vault", test_character_vault);
	g_test_add_func("/online/store/character-ship", test_character_ship);

	g_test_add_func("/server-store/realm-v9", test_realm_v9);
	return g_test_run();
}
