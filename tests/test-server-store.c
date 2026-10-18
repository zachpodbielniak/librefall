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
 *   - account and realm records of formats 1 .. 3 convert to format 4
 *     field by field, the v1 -> v4 jump in one conversion through every
 *     document step and both section steps; format 4 (M18 U18.3) adds
 *     the realm's and each account's "estate" section;
 *   - M18's business and warden records (from format 4) read as they
 *     are, an older one is refused; the account and realm sections the
 *     estate writes keep every other section;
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

/* the "estate" section a conversion adds to an account (M18) */
static void
assert_empty_estate(GVariant *record)
{
	g_autoptr(GVariant) estate = NULL;
	g_autoptr(GVariant) inbox = NULL;
	gint64 earned;
	guint version;

	estate = section(record, "estate", &version);
	g_assert_cmpuint(version, ==, 1);
	inbox = g_variant_lookup_value(estate, "inbox", G_VARIANT_TYPE("a(sx)"));
	g_assert_nonnull(inbox);
	g_assert_cmpuint(g_variant_n_children(inbox), ==, 0);
	g_assert_true(g_variant_lookup(estate, "earned", "x", &earned));
	g_assert_cmpint(earned, ==, 0);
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
	g_assert_cmpuint(steps, ==, 5);
	assert_empty_estate(converted);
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
	/* the document steps 2 -> 3 and 3 -> 4 and the profile step 2 -> 3 */
	g_assert_cmpuint(steps, ==, 3);
	assert_empty_estate(converted);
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
	/* M18: the document step 3 -> 4 (the estate inbox) */
	g_assert_cmpuint(steps, ==, 1);
	assert_empty_estate(converted);
	profile = section(converted, "profile", NULL);
	g_assert_true(g_variant_lookup(profile, "role", "&s", &role));
	g_assert_cmpstr(role, ==, "moderator");
}

/* format 4: current, its inbox read as written */
static void
test_account_v4(void)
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

	stored = load_fixture("v4/account-wren.gvariant");
	converted = lf_server_store_convert(LF_SERVER_RECORD_ACCOUNT, stored, &steps, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(steps, ==, 0);
	estate = section(converted, "estate", NULL);
	g_assert_true(g_variant_lookup(estate, "earned", "x", &earned));
	g_assert_cmpint(earned, ==, 528);
	inbox = g_variant_lookup_value(estate, "inbox", G_VARIANT_TYPE("a(sx)"));
	g_assert_cmpuint(g_variant_n_children(inbox), ==, 2);
	g_variant_get_child(inbox, 1, "(&sx)", &what, &amount);
	g_assert_cmpstr(what, ==, "Wren's Sundries week");
	g_assert_cmpint(amount, ==, -12);
}

/* M18's record kinds: current at format 4, nothing older exists */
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

	stored = load_fixture("v4/business-b207-213-40.gvariant");
	converted = lf_server_store_convert(LF_SERVER_RECORD_BUSINESS, stored, &steps, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(steps, ==, 0);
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
	stored = load_fixture("v4/warden.gvariant");
	converted = lf_server_store_convert(LF_SERVER_RECORD_WARDEN, stored, &steps, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(steps, ==, 0);
	wagons = section(converted, "wagons", &version);
	g_assert_cmpuint(version, ==, 1);
	list = g_variant_lookup_value(wagons, "wagons", G_VARIANT_TYPE("aa{sv}"));
	g_assert_cmpuint(g_variant_n_children(list), ==, 2);

	/* no server wrote a business before format 4: such a record is refused */
	older = g_variant_ref_sink(g_variant_parse(G_VARIANT_TYPE(LRG_SAVE_DOCUMENT_VARIANT_TYPE),
		"(uint32 3, {'business': <@a{sv} {}>}, {'business': uint32 1})", NULL, NULL, &error));
	g_assert_no_error(error);
	result = lf_server_store_convert(LF_SERVER_RECORD_BUSINESS, older, NULL, &error);
	g_assert_null(result);
	g_assert_error(error, LF_ERROR, LF_ERROR_INCOMPATIBLE);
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
	g_assert_cmpuint(steps, ==, 5);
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
	g_assert_cmpuint(steps, ==, 3);
	realm = section(converted, "realm", NULL);
	g_assert_true(g_variant_lookup(realm, "motd", "&s", &text));
	g_assert_cmpstr(text, ==, "Mind the rats");

	/* format 3 (M16's): only the estate section is new, the rest as stored */
	g_clear_pointer(&stored, g_variant_unref);
	g_clear_pointer(&converted, g_variant_unref);
	g_clear_pointer(&realm, g_variant_unref);
	g_clear_pointer(&stats, g_variant_unref);
	stored = load_fixture("v3/realm.gvariant");
	converted = lf_server_store_convert(LF_SERVER_RECORD_REALM, stored, &steps, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(steps, ==, 1);
	realm = section(converted, "realm", NULL);
	g_assert_true(g_variant_lookup(realm, "next-entity", "t", &next));
	g_assert_cmpuint(next, ==, 4711);
	stats = section(converted, "stats", NULL);
	g_assert_true(g_variant_lookup(stats, "logins", "t", &logins));
	g_assert_cmpuint(logins, ==, 120);
	{
		g_autoptr(GVariant) estate = NULL;
		g_autoptr(GVariant) businesses = NULL;
		guint64 week;

		estate = section(converted, "estate", &version);
		g_assert_cmpuint(version, ==, 1);
		g_assert_true(g_variant_lookup(estate, "week", "t", &week));
		g_assert_cmpuint(week, ==, 0);
		businesses = g_variant_lookup_value(estate, "businesses", G_VARIANT_TYPE_STRING_ARRAY);
		g_assert_cmpuint(g_variant_n_children(businesses), ==, 0);
	}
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
		"(uint32 5, {'profile': <@a{sv} {}>}, {'profile': uint32 4})", NULL, NULL, &error));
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

	/* the old bytes are kept, the record itself is format 3 */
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

/* the estate's sections and records through a real store (M18) */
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
	g_variant_dict_insert_value(&dict, "businesses", g_variant_new_strv((const gchar *[]){ "b1-1-1" }, 1));
	g_assert_true(lf_server_store_save_realm_section(store, "estate", g_variant_dict_end(&dict), &error));
	g_assert_no_error(error);
	g_assert_true(lf_server_store_save_realm(store, realm, NULL, &error));
	g_clear_object(&store);
	g_clear_pointer(&realm, g_variant_unref);

	/* an account with a profile: the estate inbox written while it is away,
	 * the profile kept, and the next profile save keeping the inbox */
	store = lf_server_store_new(":memory:", &error);
	g_assert_no_error(error);
	realm = lf_server_store_load_realm(store, "Estate Realm", &error);
	g_assert_no_error(error);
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
	g_test_add_func("/online/store/account-v4", test_account_v4);
	g_test_add_func("/online/store/estate-records", test_estate_records);
	g_test_add_func("/online/store/estate-sections", test_store_estate);
	g_test_add_func("/online/store/realm", test_realm);
	g_test_add_func("/online/store/refused", test_refused);
	g_test_add_func("/online/store/converts-on-read", test_store_converts);
	g_test_add_func("/online/store/new-realm", test_store_new_realm);
	g_test_add_func("/online/config", test_config);

	return g_test_run();
}
