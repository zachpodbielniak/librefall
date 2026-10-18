/*
 * lf-server-store.c - the server's persistent state, versioned and
 * converted step by step
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M16 unit U16.1.  Records are LrgSaveDocument variants in an
 * LrgMmoStore.  The history of the layouts (docs/online/state.org):
 *
 *   realm record
 *     format 1: "realm" v1 {name s, created x}
 *     format 2: (document step 1 -> 2 changed account records only)
 *               "realm" v2 adds motd s
 *     format 3: document step 2 -> 3 adds "stats" v1 {logins t,
 *               peak-players u}; "realm" v3 adds next-entity t and
 *               protocol u
 *   account record
 *     format 1: "player" v1 {name s, zone s, x d, y d, z d}
 *     format 2: document step 1 -> 2 renames "player" to "profile";
 *               "profile" v2 holds space s and position (ddd) instead of
 *               zone and three numbers
 *     format 3: document step 2 -> 3 adds "settings" v1 {}; "profile" v3
 *               names display-name s (was name) and adds role s,
 *               created x and last-seen x
 *     format 4: (document step 3 -> 4 changed realm records only)
 *   realm record, format 4 (M18): document step 3 -> 4 adds "market" v1
 *               {next-lot t, next-item t, next-trade t}
 *   house record (M18, from format 4): "house" v1 {id s, region i},
 *               "listings" v1 {entries aa{sv}}, "history" v1
 *               {kinds a{sv}: kind -> a(xx) price and time}
 *   mailbox record (M18, from format 4): "mailbox" v1 {next t,
 *               entries aa{sv}}
 *   format 5 (M18, U18.2): document step 4 -> 5 adds the realm's
 *               "crafting" v1 {pending as}; account, house and mailbox
 *               records are unchanged (no-op steps)
 *   crafter record (from format 5): "professions" v1 {state a{sv},
 *               journal aa{sv}, gathered a{sx}}
 *   board record (from format 5): "orders" v1 {entries aa{sv}}
 *
 * A record read in an older format is converted and written back at
 * once, the stored bytes kept under "<key>.v<N>" the first time, so the
 * administrator can always go back.
 */

#include "librefall.h"

#include <string.h>
#include <glib/gstdio.h>
#include <libregnum.h>

G_DEFINE_ENUM_TYPE(LfServerRecordKind, lf_server_record_kind,
	G_DEFINE_ENUM_VALUE(LF_SERVER_RECORD_REALM, "realm"),
	G_DEFINE_ENUM_VALUE(LF_SERVER_RECORD_ACCOUNT, "account"),
	G_DEFINE_ENUM_VALUE(LF_SERVER_RECORD_HOUSE, "house"),
	G_DEFINE_ENUM_VALUE(LF_SERVER_RECORD_MAILBOX, "mailbox"),
	G_DEFINE_ENUM_VALUE(LF_SERVER_RECORD_CRAFTER, "crafter"),
	G_DEFINE_ENUM_VALUE(LF_SERVER_RECORD_BOARD, "board"))

/* current section versions */
#define REALM_SECTION_VERSION    (3)
#define STATS_SECTION_VERSION    (1)
#define PROFILE_SECTION_VERSION  (3)
#define SETTINGS_SECTION_VERSION (1)
/* M18 (U18.1) */
#define MARKET_SECTION_VERSION   (1)
#define HOUSE_SECTION_VERSION    (1)
#define LISTINGS_SECTION_VERSION (1)
#define HISTORY_SECTION_VERSION  (1)
#define MAILBOX_SECTION_VERSION  (1)
/* M18 (U18.2) */
#define CRAFTING_SECTION_VERSION    (1)
#define PROFESSIONS_SECTION_VERSION (1)
#define ORDERS_SECTION_VERSION      (1)

#define REALM_KEY "librefall/realm"
#define ACCOUNT_KEY_PREFIX "librefall/account/"
#define HOUSE_KEY_PREFIX "librefall/house/"
#define MAILBOX_KEY_PREFIX "librefall/mailbox/"
#define CRAFTER_KEY_PREFIX "librefall/crafter/"
#define BOARD_KEY_PREFIX "librefall/board/"

/* the first format a market record kind exists in */
#define MARKET_RECORDS_FORMAT (4)

/* the first format the crafting record kinds exist in (M18, U18.2) */
#define CRAFTING_RECORDS_FORMAT (5)

struct _LfServerStore {
	GObject      parent_instance;
	LrgMmoStore *store;        /* owned */
	gchar       *location;
	GHashTable  *revisions;    /* key -> guint64*: the revision last read or written */
	GVariant    *stats;        /* the realm's stats section, after load_realm */
	GHashTable  *settings;     /* account -> its "settings" section, kept across saves */
	GHashTable  *realm_extra;  /* realm section name -> GVariant* (M18: "market") */
	guint        conversions;
};

G_DEFINE_FINAL_TYPE(LfServerStore, lf_server_store, G_TYPE_OBJECT)

/* ------------------------------------------------------------------ */
/* Dictionaries                                                       */

/* a copy of @dict with @key set to @value (floating, sunk here) */
static GVariant *
dict_set(
	GVariant    *dict,
	const gchar *key,
	GVariant    *value
){
	GVariantDict d;

	g_variant_dict_init(&d, dict);
	g_variant_dict_insert_value(&d, key, value);
	return g_variant_ref_sink(g_variant_dict_end(&d));
}

/* a copy of @dict without @key */
static GVariant *
dict_remove(
	GVariant    *dict,
	const gchar *key
){
	GVariantDict d;

	g_variant_dict_init(&d, dict);
	g_variant_dict_remove(&d, key);
	return g_variant_ref_sink(g_variant_dict_end(&d));
}

static gboolean
step_failed(
	GError      **error,
	const gchar  *what
){
	g_set_error(error, LRG_SAVE_ERROR, LRG_SAVE_ERROR_STEP_FAILED, "server state: %s", what);
	return FALSE;
}

/* ------------------------------------------------------------------ */
/* Steps: realm record                                                */

/* format 1 -> 2 changed account records only */
static gboolean
realm_document_1_to_2(
	LrgSaveDocument  *document,
	gpointer          user_data,
	GError          **error
){
	(void)document;
	(void)user_data;
	(void)error;
	return TRUE;
}

/* format 2 -> 3: the realm counts logins and its busiest moment */
static gboolean
realm_document_2_to_3(
	LrgSaveDocument  *document,
	gpointer          user_data,
	GError          **error
){
	GVariantDict stats;

	(void)user_data;
	(void)error;
	if (!lrg_save_document_has_section(document, "stats")) {
		g_variant_dict_init(&stats, NULL);
		g_variant_dict_insert(&stats, "logins", "t", (guint64)0);
		g_variant_dict_insert(&stats, "peak-players", "u", (guint32)0);
		lrg_save_document_set_section(document, "stats", g_variant_dict_end(&stats), 1);
	}
	return TRUE;
}

/* format 3 -> 4 (M18): the market's id counters */
static gboolean
realm_document_3_to_4(
	LrgSaveDocument  *document,
	gpointer          user_data,
	GError          **error
){
	GVariantDict market;

	(void)user_data;
	(void)error;
	if (!lrg_save_document_has_section(document, "market")) {
		g_variant_dict_init(&market, NULL);
		g_variant_dict_insert(&market, "next-lot", "t", (guint64)1);
		g_variant_dict_insert(&market, "next-item", "t", (guint64)1);
		g_variant_dict_insert(&market, "next-trade", "t", (guint64)1);
		lrg_save_document_set_section(document, "market", g_variant_dict_end(&market),
		                              MARKET_SECTION_VERSION);
	}
	return TRUE;
}

/* format 4 -> 5 (M18, U18.2): the accounts with crafts to finish */
static gboolean
realm_document_4_to_5(
	LrgSaveDocument  *document,
	gpointer          user_data,
	GError          **error
){
	GVariantDict crafting;

	(void)user_data;
	(void)error;
	if (!lrg_save_document_has_section(document, "crafting")) {
		g_variant_dict_init(&crafting, NULL);
		g_variant_dict_insert_value(&crafting, "pending", g_variant_new_strv(NULL, 0));
		lrg_save_document_set_section(document, "crafting", g_variant_dict_end(&crafting),
		                              CRAFTING_SECTION_VERSION);
	}
	return TRUE;
}

/* format 4 -> 5 changed realm records only (accounts, houses, mailboxes) */
static gboolean
other_document_4_to_5(
	LrgSaveDocument  *document,
	gpointer          user_data,
	GError          **error
){
	(void)document;
	(void)user_data;
	(void)error;
	return TRUE;
}

/* format 3 -> 4 changed realm records only */
static gboolean
account_document_3_to_4(
	LrgSaveDocument  *document,
	gpointer          user_data,
	GError          **error
){
	(void)document;
	(void)user_data;
	(void)error;
	return TRUE;
}

/* realm v1 -> v2: the message of the day */
static GVariant *
realm_section_1_to_2(
	GVariant  *state,
	gpointer   user_data,
	GError   **error
){
	(void)user_data;
	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT)) {
		step_failed(error, "realm v1 is not a dictionary");
		return NULL;
	}
	return dict_set(state, "motd", g_variant_new_string(""));
}

/* realm v2 -> v3: the entity id counter and the protocol last served */
static GVariant *
realm_section_2_to_3(
	GVariant  *state,
	gpointer   user_data,
	GError   **error
){
	g_autoptr(GVariant) with_next = NULL;

	(void)user_data;
	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT)) {
		step_failed(error, "realm v2 is not a dictionary");
		return NULL;
	}
	with_next = dict_set(state, "next-entity", g_variant_new_uint64(1));
	return dict_set(with_next, "protocol", g_variant_new_uint32(LF_ONLINE_PROTOCOL_VERSION));
}

/* ------------------------------------------------------------------ */
/* Steps: account record                                              */

/* format 1 -> 2: "player" becomes "profile" (its own version stays) */
static gboolean
account_document_1_to_2(
	LrgSaveDocument  *document,
	gpointer          user_data,
	GError          **error
){
	(void)user_data;
	if (!lrg_save_document_has_section(document, "player"))
		return step_failed(error, "account format 1 without its player section");
	return lrg_save_document_rename_section(document, "player", "profile", error);
}

/* format 2 -> 3: per-account settings */
static gboolean
account_document_2_to_3(
	LrgSaveDocument  *document,
	gpointer          user_data,
	GError          **error
){
	(void)user_data;
	(void)error;
	if (!lrg_save_document_has_section(document, "settings"))
		lrg_save_document_set_section(document, "settings",
		                              g_variant_new_array(G_VARIANT_TYPE("{sv}"), NULL, 0), 1);
	return TRUE;
}

/* profile v1 -> v2: zone becomes space, x / y / z one position */
static GVariant *
profile_section_1_to_2(
	GVariant  *state,
	gpointer   user_data,
	GError   **error
){
	g_autoptr(GVariant) a = NULL;
	g_autoptr(GVariant) b = NULL;
	g_autoptr(GVariant) c = NULL;
	g_autoptr(GVariant) d = NULL;
	g_autoptr(GVariant) e = NULL;
	const gchar *zone;
	gdouble x;
	gdouble y;
	gdouble z;
	GVariantDict dict;

	(void)user_data;
	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT)) {
		step_failed(error, "profile v1 is not a dictionary");
		return NULL;
	}
	g_variant_dict_init(&dict, state);
	if (!g_variant_dict_lookup(&dict, "zone", "&s", &zone))
		zone = "";
	if (!g_variant_dict_lookup(&dict, "x", "d", &x))
		x = 0.0;
	if (!g_variant_dict_lookup(&dict, "y", "d", &y))
		y = 0.0;
	if (!g_variant_dict_lookup(&dict, "z", "d", &z))
		z = 0.0;
	/* a zone the server no longer accepts is forgotten, never guessed at */
	a = dict_set(state, "space",
	             g_variant_new_string(lf_online_room_key_parse(zone, NULL, NULL, NULL) ? zone : ""));
	g_variant_dict_clear(&dict);
	b = dict_set(a, "position", g_variant_new("(ddd)", x, y, z));
	c = dict_remove(b, "zone");
	d = dict_remove(c, "x");
	e = dict_remove(d, "y");
	return dict_remove(e, "z");
}

/* profile v2 -> v3: display-name, role, created and last-seen */
static GVariant *
profile_section_2_to_3(
	GVariant  *state,
	gpointer   user_data,
	GError   **error
){
	g_autoptr(GVariant) a = NULL;
	g_autoptr(GVariant) b = NULL;
	g_autoptr(GVariant) c = NULL;
	g_autoptr(GVariant) d = NULL;
	const gchar *name;
	GVariantDict dict;
	gchar *copy;

	(void)user_data;
	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT)) {
		step_failed(error, "profile v2 is not a dictionary");
		return NULL;
	}
	g_variant_dict_init(&dict, state);
	if (!g_variant_dict_lookup(&dict, "name", "&s", &name))
		name = "";
	copy = g_strdup(name);
	g_variant_dict_clear(&dict);

	a = dict_set(state, "display-name", g_variant_new_take_string(copy));
	b = dict_remove(a, "name");
	c = dict_set(b, "role", g_variant_new_string("player"));
	/* the old layouts did not record when: 0 means "before format 3" */
	d = dict_set(c, "created", g_variant_new_int64(0));
	return dict_set(d, "last-seen", g_variant_new_int64(0));
}

/* ------------------------------------------------------------------ */
/* Migrators                                                          */

static LrgSaveMigrator *
build_migrator(LfServerRecordKind kind)
{
	g_autoptr(LrgSaveMigrator) migrator = NULL;
	g_autoptr(GError) error = NULL;
	gboolean ok;

	migrator = lrg_save_migrator_new();
	lrg_save_migrator_set_current_format(migrator, LF_SERVER_STATE_FORMAT);
	if (kind == LF_SERVER_RECORD_REALM) {
		lrg_save_migrator_set_section_version(migrator, "realm", REALM_SECTION_VERSION);
		lrg_save_migrator_set_section_version(migrator, "stats", STATS_SECTION_VERSION);
		lrg_save_migrator_set_section_version(migrator, "market", MARKET_SECTION_VERSION);
		lrg_save_migrator_set_section_version(migrator, "crafting", CRAFTING_SECTION_VERSION);
		ok = lrg_save_migrator_add_document_step(migrator, 4,
		         "realm: the crafting section (accounts with crafts to finish)",
		         realm_document_4_to_5, NULL, NULL, &error) &&
		     lrg_save_migrator_add_document_step(migrator, 3,
		         "realm: the market's id counters",
		         realm_document_3_to_4, NULL, NULL, &error) &&
		     lrg_save_migrator_add_document_step(migrator, 1,
		         "realm: format 2 changed account records only",
		         realm_document_1_to_2, NULL, NULL, &error) &&
		     lrg_save_migrator_add_document_step(migrator, 2,
		         "realm: the stats section (logins, peak players)",
		         realm_document_2_to_3, NULL, NULL, &error) &&
		     lrg_save_migrator_add_section_step(migrator, "realm", 1,
		         "realm: the message of the day",
		         realm_section_1_to_2, NULL, NULL, &error) &&
		     lrg_save_migrator_add_section_step(migrator, "realm", 2,
		         "realm: the entity counter and the protocol served",
		         realm_section_2_to_3, NULL, NULL, &error);
	} else if (kind == LF_SERVER_RECORD_HOUSE) {
		/* market records begin at format 4: no steps yet */
		lrg_save_migrator_set_section_version(migrator, "house", HOUSE_SECTION_VERSION);
		lrg_save_migrator_set_section_version(migrator, "listings", LISTINGS_SECTION_VERSION);
		lrg_save_migrator_set_section_version(migrator, "history", HISTORY_SECTION_VERSION);
		ok = lrg_save_migrator_add_document_step(migrator, 4,
		         "house: format 5 changed realm records only",
		         other_document_4_to_5, NULL, NULL, &error);
	} else if (kind == LF_SERVER_RECORD_MAILBOX) {
		lrg_save_migrator_set_section_version(migrator, "mailbox", MAILBOX_SECTION_VERSION);
		ok = lrg_save_migrator_add_document_step(migrator, 4,
		         "mailbox: format 5 changed realm records only",
		         other_document_4_to_5, NULL, NULL, &error);
	} else if (kind == LF_SERVER_RECORD_CRAFTER) {
		/* crafting records begin at format 5: no steps yet */
		lrg_save_migrator_set_section_version(migrator, "professions", PROFESSIONS_SECTION_VERSION);
		ok = TRUE;
	} else if (kind == LF_SERVER_RECORD_BOARD) {
		lrg_save_migrator_set_section_version(migrator, "orders", ORDERS_SECTION_VERSION);
		ok = TRUE;
	} else {
		lrg_save_migrator_set_section_version(migrator, "profile", PROFILE_SECTION_VERSION);
		lrg_save_migrator_set_section_version(migrator, "settings", SETTINGS_SECTION_VERSION);
		ok = lrg_save_migrator_add_document_step(migrator, 4,
		         "account: format 5 changed realm records only",
		         other_document_4_to_5, NULL, NULL, &error) &&
		     lrg_save_migrator_add_document_step(migrator, 3,
		         "account: format 4 changed realm records only",
		         account_document_3_to_4, NULL, NULL, &error) &&
		     lrg_save_migrator_add_document_step(migrator, 1,
		         "account: the player section is the profile",
		         account_document_1_to_2, NULL, NULL, &error) &&
		     lrg_save_migrator_add_document_step(migrator, 2,
		         "account: the settings section",
		         account_document_2_to_3, NULL, NULL, &error) &&
		     lrg_save_migrator_add_section_step(migrator, "profile", 1,
		         "profile: space and one position",
		         profile_section_1_to_2, NULL, NULL, &error) &&
		     lrg_save_migrator_add_section_step(migrator, "profile", 2,
		         "profile: display name, role, created, last seen",
		         profile_section_2_to_3, NULL, NULL, &error);
	}
	/* the table above is constant: a failure is a programming error */
	if (!ok)
		g_error("server store: bad migration table: %s", error->message);
	return g_steal_pointer(&migrator);
}

/* one migrator per kind, built once and never changed (thread-safe use) */
static LrgSaveMigrator *
get_migrator(LfServerRecordKind kind)
{
	static gsize once[LF_SERVER_RECORD_BOARD + 1] = { 0, 0, 0, 0, 0, 0 };
	static LrgSaveMigrator *migrators[LF_SERVER_RECORD_BOARD + 1] = { NULL, NULL, NULL, NULL, NULL, NULL };

	if ((guint)kind > LF_SERVER_RECORD_BOARD)
		kind = LF_SERVER_RECORD_ACCOUNT;
	if (g_once_init_enter(&once[kind])) {
		migrators[kind] = build_migrator(kind);
		g_once_init_leave(&once[kind], 1);
	}
	return migrators[kind];
}

GVariant *
lf_server_store_convert(
	LfServerRecordKind   kind,
	GVariant            *stored,
	guint               *steps,
	GError             **error
){
	g_autoptr(LrgSaveDocument) document = NULL;
	g_autoptr(GPtrArray) applied = NULL;
	g_autoptr(GError) local = NULL;
	gint code;

	g_return_val_if_fail(stored != NULL, NULL);

	if (steps != NULL)
		*steps = 0;
	if (!g_variant_is_of_type(stored, G_VARIANT_TYPE(LRG_SAVE_DOCUMENT_VARIANT_TYPE))) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "server %s record: not a state document",
		            lf_enum_to_nick(LF_TYPE_SERVER_RECORD_KIND, (gint)kind));
		return NULL;
	}
	document = lrg_save_document_new_from_variant(stored, &local);
	if (document == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "server %s record: %s",
		            lf_enum_to_nick(LF_TYPE_SERVER_RECORD_KIND, (gint)kind), local->message);
		return NULL;
	}
	if ((kind == LF_SERVER_RECORD_HOUSE || kind == LF_SERVER_RECORD_MAILBOX) &&
	    lrg_save_document_get_format_version(document) < MARKET_RECORDS_FORMAT) {
		g_set_error(error, LF_ERROR, LF_ERROR_INCOMPATIBLE,
		            "server %s record: format %u is older than the market",
		            lf_enum_to_nick(LF_TYPE_SERVER_RECORD_KIND, (gint)kind),
		            lrg_save_document_get_format_version(document));
		return NULL;
	}
	if ((kind == LF_SERVER_RECORD_CRAFTER || kind == LF_SERVER_RECORD_BOARD) &&
	    lrg_save_document_get_format_version(document) < CRAFTING_RECORDS_FORMAT) {
		g_set_error(error, LF_ERROR, LF_ERROR_INCOMPATIBLE,
		            "server %s record: format %u is older than online crafting",
		            lf_enum_to_nick(LF_TYPE_SERVER_RECORD_KIND, (gint)kind),
		            lrg_save_document_get_format_version(document));
		return NULL;
	}
	if (!lrg_save_migrator_migrate_document(get_migrator(kind), document, &applied, &local)) {
		code = LF_ERROR_FAILED;
		if (local->domain == LRG_SAVE_ERROR) {
			switch (local->code) {
			case LRG_SAVE_ERROR_VERSION_MISMATCH:
			case LRG_SAVE_ERROR_MISSING_STEP:
				code = LF_ERROR_INCOMPATIBLE;
				break;
			case LRG_SAVE_ERROR_STEP_FAILED:
			case LRG_SAVE_ERROR_CORRUPT:
				code = LF_ERROR_INVALID_DATA;
				break;
			default:
				break;
			}
		}
		g_set_error(error, LF_ERROR, code, "server %s record: %s",
		            lf_enum_to_nick(LF_TYPE_SERVER_RECORD_KIND, (gint)kind), local->message);
		return NULL;
	}
	if (steps != NULL)
		*steps = applied != NULL ? applied->len : 0;
	return g_variant_ref_sink(lrg_save_document_to_variant(document));
}

/* ------------------------------------------------------------------ */
/* Store                                                              */

static void
lf_server_store_finalize(GObject *object)
{
	LfServerStore *self;

	self = LF_SERVER_STORE(object);
	g_clear_object(&self->store);
	g_clear_pointer(&self->location, g_free);
	g_clear_pointer(&self->revisions, g_hash_table_unref);
	g_clear_pointer(&self->stats, g_variant_unref);
	g_clear_pointer(&self->settings, g_hash_table_unref);
	g_clear_pointer(&self->realm_extra, g_hash_table_unref);

	G_OBJECT_CLASS(lf_server_store_parent_class)->finalize(object);
}

static void
lf_server_store_class_init(LfServerStoreClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_server_store_finalize;
}

static void
lf_server_store_init(LfServerStore *self)
{
	self->revisions = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
	self->settings = g_hash_table_new_full(g_str_hash, g_str_equal, g_free,
	                                       (GDestroyNotify)g_variant_unref);
	self->realm_extra = g_hash_table_new_full(g_str_hash, g_str_equal, g_free,
	                                          (GDestroyNotify)g_variant_unref);
}

/* the market's counters of a new realm (and of realm step 3 -> 4) */
static GVariant *
new_market_section(void)
{
	GVariantDict market;

	g_variant_dict_init(&market, NULL);
	g_variant_dict_insert(&market, "next-lot", "t", (guint64)1);
	g_variant_dict_insert(&market, "next-item", "t", (guint64)1);
	g_variant_dict_insert(&market, "next-trade", "t", (guint64)1);
	return g_variant_ref_sink(g_variant_dict_end(&market));
}

LfServerStore *
lf_server_store_new(
	const gchar  *location,
	GError      **error
){
	g_autoptr(LfServerStore) self = NULL;
	g_autoptr(GError) local = NULL;

	g_return_val_if_fail(location != NULL && location[0] != '\0', NULL);

	self = (LfServerStore *)g_object_new(LF_TYPE_SERVER_STORE, NULL);
	self->location = g_strdup(location);
	if (g_str_has_prefix(location, "postgres:")) {
		self->store = lrg_mmo_store_new_postgres(location + strlen("postgres:"), &local);
	} else {
		if (g_strcmp0(location, ":memory:") != 0) {
			g_autofree gchar *dir = NULL;

			dir = g_path_get_dirname(location);
			if (g_mkdir_with_parents(dir, 0700) != 0) {
				g_set_error(error, LF_ERROR, LF_ERROR_IO, "server store %s: cannot create %s",
				            location, dir);
				return NULL;
			}
		}
		self->store = lrg_mmo_store_new(location, &local);
	}
	if (self->store == NULL) {
		/* never echo a connection string: it may hold a password */
		g_set_error(error, LF_ERROR, LF_ERROR_IO, "server store %s: %s",
		            g_str_has_prefix(location, "postgres:") ? "postgres:..." : location,
		            local->message);
		return NULL;
	}
	return g_steal_pointer(&self);
}

const gchar *
lf_server_store_get_location(LfServerStore *self)
{
	g_return_val_if_fail(LF_IS_SERVER_STORE(self), NULL);
	return self->location;
}

guint
lf_server_store_get_conversions(LfServerStore *self)
{
	g_return_val_if_fail(LF_IS_SERVER_STORE(self), 0);
	return self->conversions;
}

static guint64
cached_revision(
	LfServerStore *self,
	const gchar   *key
){
	guint64 *revision;

	revision = (guint64 *)g_hash_table_lookup(self->revisions, key);
	return revision != NULL ? *revision : 0;
}

static void
cache_revision(
	LfServerStore *self,
	const gchar   *key,
	guint64        revision
){
	g_hash_table_replace(self->revisions, g_strdup(key), g_memdup2(&revision, sizeof(revision)));
}

/*
 * write_document:
 * Writes @document (a state variant) to @key at the cached revision, and
 * with @backup the old bytes to "<key>.v<N>" when that key is free, in
 * one transaction.
 */
static gboolean
write_document(
	LfServerStore  *self,
	const gchar    *key,
	GVariant       *document,
	GBytes         *backup,
	guint           backup_format,
	GError        **error
){
	g_autoptr(GVariant) normal = NULL;
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(GError) local = NULL;
	g_autofree gchar *backup_key = NULL;
	GVariantBuilder changes;
	guint64 revision;

	normal = g_variant_get_normal_form(document);
	bytes = g_variant_get_data_as_bytes(normal);
	revision = cached_revision(self, key);

	g_variant_builder_init(&changes, G_VARIANT_TYPE("a(stay)"));
	g_variant_builder_add(&changes, "(st@ay)", key, revision,
	                      g_variant_new_from_bytes(G_VARIANT_TYPE_BYTESTRING, bytes, TRUE));
	if (backup != NULL) {
		g_autoptr(GBytes) existing = NULL;
		g_autoptr(GError) missing = NULL;
		guint64 backup_revision;

		backup_key = g_strdup_printf("%s.v%u", key, backup_format);
		existing = lrg_mmo_store_read(self->store, backup_key, &backup_revision, &missing);
		if (existing == NULL)
			g_variant_builder_add(&changes, "(st@ay)", backup_key, (guint64)0,
			                      g_variant_new_from_bytes(G_VARIANT_TYPE_BYTESTRING, backup, TRUE));
	}
	if (!lrg_mmo_store_commit(self->store, g_variant_builder_end(&changes), &local)) {
		g_set_error(error, LF_ERROR, LF_ERROR_IO, "server store %s: %s", key, local->message);
		return FALSE;
	}
	cache_revision(self, key, revision + 1);
	return TRUE;
}

/*
 * read_document:
 * Reads @key, converts it to the current format (writing the conversion
 * back with a backup of the old bytes) and returns the document, or
 * %NULL with LF_ERROR_NOT_FOUND when the key is missing.
 */
static LrgSaveDocument *
read_document(
	LfServerStore       *self,
	LfServerRecordKind   kind,
	const gchar         *key,
	GError             **error
){
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(GVariant) stored = NULL;
	g_autoptr(GVariant) current = NULL;
	g_autoptr(GError) local = NULL;
	guint64 revision;
	guint steps;
	guint format;

	revision = 0;
	bytes = lrg_mmo_store_read(self->store, key, &revision, &local);
	if (bytes == NULL) {
		if (g_error_matches(local, G_IO_ERROR, G_IO_ERROR_NOT_FOUND)) {
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "server store: no record %s", key);
			return NULL;
		}
		g_set_error(error, LF_ERROR, LF_ERROR_IO, "server store %s: %s", key, local->message);
		return NULL;
	}
	cache_revision(self, key, revision);

	stored = g_variant_ref_sink(g_variant_new_from_bytes(
		G_VARIANT_TYPE(LRG_SAVE_DOCUMENT_VARIANT_TYPE), bytes, FALSE));
	if (!g_variant_is_normal_form(stored)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "server store %s: damaged record", key);
		return NULL;
	}
	g_variant_get_child(stored, 0, "u", &format);
	current = lf_server_store_convert(kind, stored, &steps, error);
	if (current == NULL)
		return NULL;
	if (steps > 0) {
		/* converted: write it back now, the old bytes kept beside it */
		if (!write_document(self, key, current, bytes, format, error))
			return NULL;
		self->conversions++;
		g_message("server store: converted %s from format %u (%u steps)", key, format, steps);
	}
	return lrg_save_document_new_from_variant(current, error);
}

GVariant *
lf_server_store_load_realm(
	LfServerStore  *self,
	const gchar    *default_name,
	GError        **error
){
	g_autoptr(LrgSaveDocument) document = NULL;
	g_autoptr(GError) local = NULL;

	g_return_val_if_fail(LF_IS_SERVER_STORE(self), NULL);

	document = read_document(self, LF_SERVER_RECORD_REALM, REALM_KEY, &local);
	if (document == NULL) {
		GVariantDict realm;
		GVariantDict stats;
		g_autoptr(GVariant) realm_state = NULL;
		g_autoptr(GVariant) stats_state = NULL;

		if (!g_error_matches(local, LF_ERROR, LF_ERROR_NOT_FOUND)) {
			g_propagate_error(error, g_steal_pointer(&local));
			return NULL;
		}
		/* a new realm, written at once so its creation time is stable */
		g_variant_dict_init(&realm, NULL);
		g_variant_dict_insert(&realm, "name", "s", default_name != NULL ? default_name : "librefall");
		g_variant_dict_insert(&realm, "created", "x", g_get_real_time() / G_USEC_PER_SEC);
		g_variant_dict_insert(&realm, "motd", "s", "");
		g_variant_dict_insert(&realm, "next-entity", "t", (guint64)1);
		g_variant_dict_insert(&realm, "protocol", "u", (guint32)LF_ONLINE_PROTOCOL_VERSION);
		realm_state = g_variant_ref_sink(g_variant_dict_end(&realm));
		g_variant_dict_init(&stats, NULL);
		g_variant_dict_insert(&stats, "logins", "t", (guint64)0);
		g_variant_dict_insert(&stats, "peak-players", "u", (guint32)0);
		stats_state = g_variant_ref_sink(g_variant_dict_end(&stats));
		g_hash_table_replace(self->realm_extra, g_strdup("market"), new_market_section());
		{
			GVariantDict crafting;

			/* M18 (U18.2): no account has crafts to finish yet */
			g_variant_dict_init(&crafting, NULL);
			g_variant_dict_insert_value(&crafting, "pending", g_variant_new_strv(NULL, 0));
			g_hash_table_replace(self->realm_extra, g_strdup("crafting"),
			                     g_variant_ref_sink(g_variant_dict_end(&crafting)));
		}
		if (!lf_server_store_save_realm(self, realm_state, stats_state, error))
			return NULL;
		return g_variant_ref(realm_state);
	}
	g_clear_pointer(&self->stats, g_variant_unref);
	self->stats = lrg_save_document_get_section(document, "stats");
	if (self->stats != NULL)
		g_variant_ref(self->stats);
	{
		g_auto(GStrv) names = NULL;
		guint i;

		/* every other section rides along with each realm write */
		g_hash_table_remove_all(self->realm_extra);
		names = lrg_save_document_get_section_names(document);
		for (i = 0; names != NULL && names[i] != NULL; i++) {
			if (g_strcmp0(names[i], "realm") == 0 || g_strcmp0(names[i], "stats") == 0)
				continue;
			g_hash_table_replace(self->realm_extra, g_strdup(names[i]),
			                     g_variant_ref(lrg_save_document_get_section(document, names[i])));
		}
	}
	if (!lrg_save_document_has_section(document, "realm")) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "server store: the realm record has no realm");
		return NULL;
	}
	return g_variant_ref(lrg_save_document_get_section(document, "realm"));
}

GVariant *
lf_server_store_load_stats(
	LfServerStore  *self,
	GError        **error
){
	g_return_val_if_fail(LF_IS_SERVER_STORE(self), NULL);

	if (self->stats == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "server store: the realm is not loaded");
		return NULL;
	}
	return g_variant_ref(self->stats);
}

gboolean
lf_server_store_save_realm(
	LfServerStore  *self,
	GVariant       *realm,
	GVariant       *stats,
	GError        **error
){
	g_autoptr(LrgSaveDocument) document = NULL;
	g_autoptr(GVariant) realm_owned = NULL;
	g_autoptr(GVariant) stats_owned = NULL;
	g_autoptr(GVariant) out = NULL;

	g_return_val_if_fail(LF_IS_SERVER_STORE(self), FALSE);
	g_return_val_if_fail(realm != NULL, FALSE);

	realm_owned = g_variant_ref_sink(realm);
	stats_owned = stats != NULL ? g_variant_ref_sink(stats) : NULL;
	if (!g_variant_is_of_type(realm_owned, G_VARIANT_TYPE_VARDICT) ||
	    (stats_owned != NULL && !g_variant_is_of_type(stats_owned, G_VARIANT_TYPE_VARDICT))) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "server store: realm sections are a{sv}");
		return FALSE;
	}
	if (stats_owned == NULL && self->stats != NULL)
		stats_owned = g_variant_ref(self->stats);
	if (stats_owned == NULL)
		stats_owned = g_variant_ref_sink(g_variant_new_array(G_VARIANT_TYPE("{sv}"), NULL, 0));

	document = lrg_save_document_new(LF_SERVER_STATE_FORMAT);
	lrg_save_document_set_section(document, "realm", realm_owned, REALM_SECTION_VERSION);
	lrg_save_document_set_section(document, "stats", stats_owned, STATS_SECTION_VERSION);
	{
		GHashTableIter iter;
		gpointer key;
		gpointer value;

		g_hash_table_iter_init(&iter, self->realm_extra);
		while (g_hash_table_iter_next(&iter, &key, &value))
			lrg_save_document_set_section(document, (const gchar *)key, (GVariant *)value,
			                              lrg_save_migrator_get_section_version(
			                                  get_migrator(LF_SERVER_RECORD_REALM),
			                                  (const gchar *)key));
	}
	out = g_variant_ref_sink(lrg_save_document_to_variant(document));
	if (!write_document(self, REALM_KEY, out, NULL, 0, error))
		return FALSE;
	g_clear_pointer(&self->stats, g_variant_unref);
	self->stats = g_variant_ref(stats_owned);
	return TRUE;
}

GVariant *
lf_server_store_load_account(
	LfServerStore  *self,
	const gchar    *account,
	GError        **error
){
	g_autoptr(LrgSaveDocument) document = NULL;
	g_autofree gchar *key = NULL;

	g_return_val_if_fail(LF_IS_SERVER_STORE(self), NULL);

	if (!lf_online_account_is_valid(account)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "server store: bad account id");
		return NULL;
	}
	key = g_strconcat(ACCOUNT_KEY_PREFIX, account, NULL);
	document = read_document(self, LF_SERVER_RECORD_ACCOUNT, key, error);
	if (document == NULL)
		return NULL;
	if (lrg_save_document_has_section(document, "settings"))
		g_hash_table_replace(self->settings, g_strdup(account),
		                     g_variant_ref(lrg_save_document_get_section(document, "settings")));
	if (!lrg_save_document_has_section(document, "profile")) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "server store %s: no profile", key);
		return NULL;
	}
	return g_variant_ref(lrg_save_document_get_section(document, "profile"));
}

gboolean
lf_server_store_save_account(
	LfServerStore  *self,
	const gchar    *account,
	GVariant       *profile,
	GError        **error
){
	g_autoptr(LrgSaveDocument) document = NULL;
	g_autoptr(GVariant) owned = NULL;
	g_autoptr(GVariant) out = NULL;
	g_autofree gchar *key = NULL;
	GVariant *settings;

	g_return_val_if_fail(LF_IS_SERVER_STORE(self), FALSE);
	g_return_val_if_fail(profile != NULL, FALSE);

	owned = g_variant_ref_sink(profile);
	if (!lf_online_account_is_valid(account) ||
	    !g_variant_is_of_type(owned, G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "server store: bad account id or profile");
		return FALSE;
	}
	key = g_strconcat(ACCOUNT_KEY_PREFIX, account, NULL);
	document = lrg_save_document_new(LF_SERVER_STATE_FORMAT);
	lrg_save_document_set_section(document, "profile", owned, PROFILE_SECTION_VERSION);
	settings = (GVariant *)g_hash_table_lookup(self->settings, account);
	lrg_save_document_set_section(document, "settings",
	                              settings != NULL ? settings :
	                              g_variant_new_array(G_VARIANT_TYPE("{sv}"), NULL, 0),
	                              SETTINGS_SECTION_VERSION);
	out = g_variant_ref_sink(lrg_save_document_to_variant(document));
	return write_document(self, key, out, NULL, 0, error);
}

/* ------------------------------------------------------------------ */
/* M18 (U18.1): market records and the realm's extra sections         */

gpointer
lf_server_store_get_backend(LfServerStore *self)
{
	g_return_val_if_fail(LF_IS_SERVER_STORE(self), NULL);
	return self->store;
}

GVariant *
lf_server_store_load_realm_section(
	LfServerStore  *self,
	const gchar    *name,
	GError        **error
){
	GVariant *value;

	g_return_val_if_fail(LF_IS_SERVER_STORE(self), NULL);
	g_return_val_if_fail(name != NULL, NULL);

	value = (GVariant *)g_hash_table_lookup(self->realm_extra, name);
	if (value == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "server store: no realm section %s", name);
		return NULL;
	}
	return g_variant_ref(value);
}

gboolean
lf_server_store_save_realm_section(
	LfServerStore  *self,
	const gchar    *name,
	GVariant       *value,
	GError        **error
){
	g_autoptr(GVariant) owned = NULL;
	g_autoptr(GVariant) realm = NULL;
	g_autoptr(GVariant) previous = NULL;
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(GError) local = NULL;
	guint64 revision;

	g_return_val_if_fail(LF_IS_SERVER_STORE(self), FALSE);
	g_return_val_if_fail(name != NULL && value != NULL, FALSE);

	owned = g_variant_ref_sink(value);
	if (g_strcmp0(name, "realm") == 0 || g_strcmp0(name, "stats") == 0 ||
	    lrg_save_migrator_get_section_version(get_migrator(LF_SERVER_RECORD_REALM), name) == 0 ||
	    !g_variant_is_of_type(owned, G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "server store: %s is not a realm section a service may write", name);
		return FALSE;
	}
	/* the realm section itself is re-read: the record holds all of them */
	bytes = lrg_mmo_store_read(self->store, REALM_KEY, &revision, &local);
	if (bytes == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "server store: the realm is not created");
		return FALSE;
	}
	{
		g_autoptr(GVariant) stored = NULL;
		g_autoptr(LrgSaveDocument) document = NULL;

		stored = g_variant_ref_sink(g_variant_new_from_bytes(
			G_VARIANT_TYPE(LRG_SAVE_DOCUMENT_VARIANT_TYPE), bytes, FALSE));
		document = lrg_save_document_new_from_variant(stored, error);
		if (document == NULL || !lrg_save_document_has_section(document, "realm")) {
			if (error != NULL && *error == NULL)
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "server store: no realm section");
			return FALSE;
		}
		realm = g_variant_ref(lrg_save_document_get_section(document, "realm"));
	}
	previous = g_hash_table_lookup(self->realm_extra, name) != NULL
	           ? g_variant_ref((GVariant *)g_hash_table_lookup(self->realm_extra, name)) : NULL;
	g_hash_table_replace(self->realm_extra, g_strdup(name), g_variant_ref(owned));
	if (!lf_server_store_save_realm(self, realm, NULL, error)) {
		/* a failed write leaves the cache as it was */
		if (previous != NULL)
			g_hash_table_replace(self->realm_extra, g_strdup(name), g_variant_ref(previous));
		else
			g_hash_table_remove(self->realm_extra, name);
		return FALSE;
	}
	return TRUE;
}

/* the key of a market record; NULL for a bad kind or name */
static gchar *
market_key(
	LfServerRecordKind  kind,
	const gchar        *name
){
	if (!lf_online_account_is_valid(name))
		return NULL;
	if (kind == LF_SERVER_RECORD_HOUSE)
		return g_strconcat(HOUSE_KEY_PREFIX, name, NULL);
	if (kind == LF_SERVER_RECORD_MAILBOX)
		return g_strconcat(MAILBOX_KEY_PREFIX, name, NULL);
	if (kind == LF_SERVER_RECORD_CRAFTER)
		return g_strconcat(CRAFTER_KEY_PREFIX, name, NULL);
	if (kind == LF_SERVER_RECORD_BOARD)
		return g_strconcat(BOARD_KEY_PREFIX, name, NULL);
	return NULL;
}

GVariant *
lf_server_store_load_sections(
	LfServerStore       *self,
	LfServerRecordKind   kind,
	const gchar         *name,
	GError             **error
){
	g_autoptr(LrgSaveDocument) document = NULL;
	g_autofree gchar *key = NULL;
	g_auto(GStrv) names = NULL;
	GVariantBuilder builder;
	guint i;

	g_return_val_if_fail(LF_IS_SERVER_STORE(self), NULL);

	key = market_key(kind, name);
	if (key == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "server store: bad market record name");
		return NULL;
	}
	document = read_document(self, kind, key, error);
	if (document == NULL)
		return NULL;
	g_variant_builder_init(&builder, G_VARIANT_TYPE_VARDICT);
	names = lrg_save_document_get_section_names(document);
	for (i = 0; names != NULL && names[i] != NULL; i++)
		g_variant_builder_add(&builder, "{sv}", names[i], lrg_save_document_get_section(document, names[i]));
	return g_variant_ref_sink(g_variant_builder_end(&builder));
}

gboolean
lf_server_store_save_sections(
	LfServerStore       *self,
	LfServerRecordKind   kind,
	const gchar         *name,
	GVariant            *sections,
	GError             **error
){
	g_autoptr(LrgSaveDocument) document = NULL;
	g_autoptr(GVariant) owned = NULL;
	g_autoptr(GVariant) out = NULL;
	g_autofree gchar *key = NULL;
	GVariantIter iter;
	const gchar *section_name;
	GVariant *value;

	g_return_val_if_fail(LF_IS_SERVER_STORE(self), FALSE);
	g_return_val_if_fail(sections != NULL, FALSE);

	owned = g_variant_ref_sink(sections);
	key = market_key(kind, name);
	if (key == NULL || !g_variant_is_of_type(owned, G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "server store: bad market record");
		return FALSE;
	}
	document = lrg_save_document_new(LF_SERVER_STATE_FORMAT);
	g_variant_iter_init(&iter, owned);
	while (g_variant_iter_next(&iter, "{&sv}", &section_name, &value)) {
		guint version;

		/* only known sections, at their current version: never an unversioned key */
		version = lrg_save_migrator_get_section_version(get_migrator(kind), section_name);
		if (version == 0) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "server store: %s records have no section %s",
			            lf_enum_to_nick(LF_TYPE_SERVER_RECORD_KIND, (gint)kind), section_name);
			g_variant_unref(value);
			return FALSE;
		}
		lrg_save_document_set_section(document, section_name, value, version);
		g_variant_unref(value);
	}
	if (cached_revision(self, key) == 0) {
		guint64 revision;
		g_autoptr(GBytes) existing = NULL;
		g_autoptr(GError) missing = NULL;

		/* a record written before but not read by this store: its revision */
		existing = lrg_mmo_store_read(self->store, key, &revision, &missing);
		if (existing != NULL)
			cache_revision(self, key, revision);
	}
	out = g_variant_ref_sink(lrg_save_document_to_variant(document));
	return write_document(self, key, out, NULL, 0, error);
}
