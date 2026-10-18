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
 *     format 4: document step 3 -> 4 adds "estate" v1 {inbox a(sx),
 *               earned x}: the income paid while the player was away
 *   realm record, format 4: document step 3 -> 4 adds "estate" v1
 *               {week t, sweeps t, businesses as}
 *   business record (M18), from format 4: "business" v1
 *   warden record (M18), from format 4: "wagons" v1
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
	G_DEFINE_ENUM_VALUE(LF_SERVER_RECORD_BUSINESS, "business"),
	G_DEFINE_ENUM_VALUE(LF_SERVER_RECORD_WARDEN, "warden"))

/* current section versions */
#define REALM_SECTION_VERSION    (3)
#define STATS_SECTION_VERSION    (1)
#define PROFILE_SECTION_VERSION  (3)
#define SETTINGS_SECTION_VERSION (1)
#define ESTATE_SECTION_VERSION   (1)   /* M18: the realm's and an account's "estate" */
#define BUSINESS_SECTION_VERSION (1)   /* M18: a business record's "business" */
#define WAGONS_SECTION_VERSION   (1)   /* M18: the warden record's "wagons" */

#define REALM_KEY "librefall/realm"
#define ACCOUNT_KEY_PREFIX "librefall/account/"
#define BUSINESS_KEY_PREFIX "librefall/business/"
#define WARDEN_KEY "librefall/warden"

struct _LfServerStore {
	GObject      parent_instance;
	LrgMmoStore *store;        /* owned */
	gchar       *location;
	GHashTable  *revisions;    /* key -> guint64*: the revision last read or written */
	GVariant    *stats;        /* the realm's stats section, after load_realm */
	GHashTable  *settings;     /* account -> its "settings" section, kept across saves */
	GVariant    *realm_estate; /* the realm's "estate" section (M18) */
	GHashTable  *estates;      /* account -> its "estate" section (M18), kept across saves */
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

/* the realm's "estate" section of a realm that has none yet (M18) */
static GVariant *
default_realm_estate(void)
{
	GVariantDict dict;

	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "week", "t", (guint64)0);
	g_variant_dict_insert(&dict, "sweeps", "t", (guint64)0);
	g_variant_dict_insert_value(&dict, "businesses", g_variant_new_strv(NULL, 0));
	return g_variant_ref_sink(g_variant_dict_end(&dict));
}

/* an account's "estate" section before anything was paid to it (M18) */
static GVariant *
default_account_estate(void)
{
	GVariantDict dict;

	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert_value(&dict, "inbox", g_variant_new_array(G_VARIANT_TYPE("(sx)"), NULL, 0));
	g_variant_dict_insert(&dict, "earned", "x", (gint64)0);
	return g_variant_ref_sink(g_variant_dict_end(&dict));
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

/* format 3 -> 4 (M18): the realm keeps its estate clock and businesses */
static gboolean
realm_document_3_to_4(
	LrgSaveDocument  *document,
	gpointer          user_data,
	GError          **error
){
	g_autoptr(GVariant) estate = NULL;

	(void)user_data;
	(void)error;
	if (!lrg_save_document_has_section(document, "estate")) {
		estate = default_realm_estate();
		lrg_save_document_set_section(document, "estate", estate, 1);
	}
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

/* format 3 -> 4 (M18): the account's estate inbox */
static gboolean
account_document_3_to_4(
	LrgSaveDocument  *document,
	gpointer          user_data,
	GError          **error
){
	g_autoptr(GVariant) estate = NULL;

	(void)user_data;
	(void)error;
	if (!lrg_save_document_has_section(document, "estate")) {
		estate = default_account_estate();
		lrg_save_document_set_section(document, "estate", estate, 1);
	}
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
	if (kind == LF_SERVER_RECORD_BUSINESS) {
		/* M18: business records start at format 4 */
		lrg_save_migrator_set_section_version(migrator, "business", BUSINESS_SECTION_VERSION);
		ok = TRUE;
	} else if (kind == LF_SERVER_RECORD_WARDEN) {
		/* M18: the warden record starts at format 4 */
		lrg_save_migrator_set_section_version(migrator, "wagons", WAGONS_SECTION_VERSION);
		ok = TRUE;
	} else if (kind == LF_SERVER_RECORD_REALM) {
		lrg_save_migrator_set_section_version(migrator, "realm", REALM_SECTION_VERSION);
		lrg_save_migrator_set_section_version(migrator, "stats", STATS_SECTION_VERSION);
		lrg_save_migrator_set_section_version(migrator, "estate", ESTATE_SECTION_VERSION);
		ok = lrg_save_migrator_add_document_step(migrator, 1,
		         "realm: format 2 changed account records only",
		         realm_document_1_to_2, NULL, NULL, &error) &&
		     lrg_save_migrator_add_document_step(migrator, 2,
		         "realm: the stats section (logins, peak players)",
		         realm_document_2_to_3, NULL, NULL, &error) &&
		     lrg_save_migrator_add_document_step(migrator, 3,
		         "realm: the estate section (the business week, the businesses)",
		         realm_document_3_to_4, NULL, NULL, &error) &&
		     lrg_save_migrator_add_section_step(migrator, "realm", 1,
		         "realm: the message of the day",
		         realm_section_1_to_2, NULL, NULL, &error) &&
		     lrg_save_migrator_add_section_step(migrator, "realm", 2,
		         "realm: the entity counter and the protocol served",
		         realm_section_2_to_3, NULL, NULL, &error);
	} else {
		lrg_save_migrator_set_section_version(migrator, "profile", PROFILE_SECTION_VERSION);
		lrg_save_migrator_set_section_version(migrator, "settings", SETTINGS_SECTION_VERSION);
		lrg_save_migrator_set_section_version(migrator, "estate", ESTATE_SECTION_VERSION);
		ok = lrg_save_migrator_add_document_step(migrator, 1,
		         "account: the player section is the profile",
		         account_document_1_to_2, NULL, NULL, &error) &&
		     lrg_save_migrator_add_document_step(migrator, 2,
		         "account: the settings section",
		         account_document_2_to_3, NULL, NULL, &error) &&
		     lrg_save_migrator_add_document_step(migrator, 3,
		         "account: the estate inbox",
		         account_document_3_to_4, NULL, NULL, &error) &&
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
	static gsize once[LF_SERVER_RECORD_WARDEN + 1];
	static LrgSaveMigrator *migrators[LF_SERVER_RECORD_WARDEN + 1];
	guint index;

	index = MIN((guint)kind, (guint)LF_SERVER_RECORD_WARDEN);
	if (g_once_init_enter(&once[index])) {
		migrators[index] = build_migrator((LfServerRecordKind)index);
		g_once_init_leave(&once[index], 1);
	}
	return migrators[index];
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
	g_clear_pointer(&self->realm_estate, g_variant_unref);
	g_clear_pointer(&self->estates, g_hash_table_unref);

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
	self->estates = g_hash_table_new_full(g_str_hash, g_str_equal, g_free,
	                                      (GDestroyNotify)g_variant_unref);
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
		if (!lf_server_store_save_realm(self, realm_state, stats_state, error))
			return NULL;
		return g_variant_ref(realm_state);
	}
	g_clear_pointer(&self->stats, g_variant_unref);
	self->stats = lrg_save_document_get_section(document, "stats");
	if (self->stats != NULL)
		g_variant_ref(self->stats);
	g_clear_pointer(&self->realm_estate, g_variant_unref);
	self->realm_estate = lrg_save_document_get_section(document, "estate");
	if (self->realm_estate != NULL)
		g_variant_ref(self->realm_estate);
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

	if (self->realm_estate == NULL)
		self->realm_estate = default_realm_estate();

	document = lrg_save_document_new(LF_SERVER_STATE_FORMAT);
	lrg_save_document_set_section(document, "realm", realm_owned, REALM_SECTION_VERSION);
	lrg_save_document_set_section(document, "stats", stats_owned, STATS_SECTION_VERSION);
	lrg_save_document_set_section(document, "estate", self->realm_estate, ESTATE_SECTION_VERSION);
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
	if (lrg_save_document_has_section(document, "estate"))
		g_hash_table_replace(self->estates, g_strdup(account),
		                     g_variant_ref(lrg_save_document_get_section(document, "estate")));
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
	GVariant *estate;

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
	/* M18: the estate inbox rides along unchanged; a record that never had
	 * one (a new account) starts empty */
	estate = (GVariant *)g_hash_table_lookup(self->estates, account);
	if (estate == NULL) {
		estate = default_account_estate();
		g_hash_table_replace(self->estates, g_strdup(account), estate);
	}
	lrg_save_document_set_section(document, "estate", estate, ESTATE_SECTION_VERSION);
	out = g_variant_ref_sink(lrg_save_document_to_variant(document));
	return write_document(self, key, out, NULL, 0, error);
}

/* ------------------------------------------------------------------ */
/* M18 (U18.3): estate records and the extra sections                  */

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
	g_return_val_if_fail(LF_IS_SERVER_STORE(self), NULL);
	g_return_val_if_fail(name != NULL, NULL);

	if (g_strcmp0(name, "estate") == 0 && self->realm_estate != NULL)
		return g_variant_ref(self->realm_estate);
	g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "server store: the realm has no section %s", name);
	return NULL;
}

gboolean
lf_server_store_save_realm_section(
	LfServerStore  *self,
	const gchar    *name,
	GVariant       *value,
	GError        **error
){
	g_autoptr(LrgSaveDocument) document = NULL;
	g_autoptr(GVariant) owned = NULL;
	g_autoptr(GVariant) out = NULL;
	g_autoptr(GError) local = NULL;

	g_return_val_if_fail(LF_IS_SERVER_STORE(self), FALSE);
	g_return_val_if_fail(name != NULL && value != NULL, FALSE);

	owned = g_variant_ref_sink(value);
	if (g_strcmp0(name, "estate") != 0 || !g_variant_is_of_type(owned, G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "server store: %s is not a realm section this server writes", name);
		return FALSE;
	}
	/* the stored record, every section kept, this one replaced */
	document = read_document(self, LF_SERVER_RECORD_REALM, REALM_KEY, &local);
	if (document == NULL) {
		g_propagate_error(error, g_steal_pointer(&local));
		return FALSE;
	}
	lrg_save_document_set_section(document, name, owned, ESTATE_SECTION_VERSION);
	out = g_variant_ref_sink(lrg_save_document_to_variant(document));
	if (!write_document(self, REALM_KEY, out, NULL, 0, error))
		return FALSE;
	g_clear_pointer(&self->realm_estate, g_variant_unref);
	self->realm_estate = g_variant_ref(owned);
	return TRUE;
}

GVariant *
lf_server_store_load_account_section(
	LfServerStore  *self,
	const gchar    *account,
	const gchar    *name,
	GError        **error
){
	g_autoptr(LrgSaveDocument) document = NULL;
	g_autofree gchar *key = NULL;
	GVariant *section;

	g_return_val_if_fail(LF_IS_SERVER_STORE(self), NULL);
	g_return_val_if_fail(name != NULL, NULL);

	if (!lf_online_account_is_valid(account) || g_strcmp0(name, "profile") == 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "server store: bad account or section");
		return NULL;
	}
	key = g_strconcat(ACCOUNT_KEY_PREFIX, account, NULL);
	document = read_document(self, LF_SERVER_RECORD_ACCOUNT, key, error);
	if (document == NULL)
		return NULL;
	section = lrg_save_document_get_section(document, name);
	if (section == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "server store %s: no section %s", key, name);
		return NULL;
	}
	return g_variant_ref(section);
}

gboolean
lf_server_store_save_account_section(
	LfServerStore  *self,
	const gchar    *account,
	const gchar    *name,
	GVariant       *value,
	GError        **error
){
	g_autoptr(LrgSaveDocument) document = NULL;
	g_autoptr(GVariant) owned = NULL;
	g_autoptr(GVariant) out = NULL;
	g_autofree gchar *key = NULL;
	guint version;

	g_return_val_if_fail(LF_IS_SERVER_STORE(self), FALSE);
	g_return_val_if_fail(name != NULL && value != NULL, FALSE);

	owned = g_variant_ref_sink(value);
	if (!lf_online_account_is_valid(account) || !g_variant_is_of_type(owned, G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "server store: bad account or section");
		return FALSE;
	}
	if (g_strcmp0(name, "estate") == 0)
		version = ESTATE_SECTION_VERSION;
	else if (g_strcmp0(name, "settings") == 0)
		version = SETTINGS_SECTION_VERSION;
	else {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "server store: %s is not an account section this server writes", name);
		return FALSE;
	}
	key = g_strconcat(ACCOUNT_KEY_PREFIX, account, NULL);
	document = read_document(self, LF_SERVER_RECORD_ACCOUNT, key, error);
	if (document == NULL)
		return FALSE;
	lrg_save_document_set_section(document, name, owned, version);
	out = g_variant_ref_sink(lrg_save_document_to_variant(document));
	if (!write_document(self, key, out, NULL, 0, error))
		return FALSE;
	/* the next profile save keeps what was written here */
	g_hash_table_replace(g_strcmp0(name, "estate") == 0 ? self->estates : self->settings,
	                     g_strdup(account), g_variant_ref(owned));
	return TRUE;
}

/* reads a one-section record of @kind at @key */
static GVariant *
load_single(
	LfServerStore       *self,
	LfServerRecordKind   kind,
	const gchar         *key,
	const gchar         *section,
	GError             **error
){
	g_autoptr(LrgSaveDocument) document = NULL;
	GVariant *value;

	document = read_document(self, kind, key, error);
	if (document == NULL)
		return NULL;
	value = lrg_save_document_get_section(document, section);
	if (value == NULL || !g_variant_is_of_type(value, G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "server store %s: no %s section", key, section);
		return NULL;
	}
	return g_variant_ref(value);
}

/* writes a one-section record; a record never read in this process is
 * read for its revision first */
static gboolean
save_single(
	LfServerStore  *self,
	const gchar    *key,
	const gchar    *section,
	guint           version,
	GVariant       *value,
	GError        **error
){
	g_autoptr(LrgSaveDocument) document = NULL;
	g_autoptr(GVariant) owned = NULL;
	g_autoptr(GVariant) out = NULL;

	owned = g_variant_ref_sink(value);
	if (!g_variant_is_of_type(owned, G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "server store %s: %s is a{sv}", key, section);
		return FALSE;
	}
	if (!g_hash_table_contains(self->revisions, key)) {
		g_autoptr(GBytes) existing = NULL;
		g_autoptr(GError) missing = NULL;
		guint64 revision;

		revision = 0;
		existing = lrg_mmo_store_read(self->store, key, &revision, &missing);
		if (existing == NULL && !g_error_matches(missing, G_IO_ERROR, G_IO_ERROR_NOT_FOUND)) {
			g_set_error(error, LF_ERROR, LF_ERROR_IO, "server store %s: %s", key, missing->message);
			return FALSE;
		}
		cache_revision(self, key, revision);
	}
	document = lrg_save_document_new(LF_SERVER_STATE_FORMAT);
	lrg_save_document_set_section(document, section, owned, version);
	out = g_variant_ref_sink(lrg_save_document_to_variant(document));
	return write_document(self, key, out, NULL, 0, error);
}

GVariant *
lf_server_store_load_business(
	LfServerStore  *self,
	const gchar    *deed,
	GError        **error
){
	g_autofree gchar *key = NULL;

	g_return_val_if_fail(LF_IS_SERVER_STORE(self), NULL);

	if (!lf_online_account_is_valid(deed)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "server store: bad deed id");
		return NULL;
	}
	key = g_strconcat(BUSINESS_KEY_PREFIX, deed, NULL);
	return load_single(self, LF_SERVER_RECORD_BUSINESS, key, "business", error);
}

gboolean
lf_server_store_save_business(
	LfServerStore  *self,
	const gchar    *deed,
	GVariant       *business,
	GError        **error
){
	g_autofree gchar *key = NULL;

	g_return_val_if_fail(LF_IS_SERVER_STORE(self), FALSE);
	g_return_val_if_fail(business != NULL, FALSE);

	if (!lf_online_account_is_valid(deed)) {
		g_variant_unref(g_variant_ref_sink(business));
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "server store: bad deed id");
		return FALSE;
	}
	key = g_strconcat(BUSINESS_KEY_PREFIX, deed, NULL);
	return save_single(self, key, "business", BUSINESS_SECTION_VERSION, business, error);
}

GVariant *
lf_server_store_load_wagons(
	LfServerStore  *self,
	GError        **error
){
	g_return_val_if_fail(LF_IS_SERVER_STORE(self), NULL);
	return load_single(self, LF_SERVER_RECORD_WARDEN, WARDEN_KEY, "wagons", error);
}

gboolean
lf_server_store_save_wagons(
	LfServerStore  *self,
	GVariant       *wagons,
	GError        **error
){
	g_return_val_if_fail(LF_IS_SERVER_STORE(self), FALSE);
	g_return_val_if_fail(wagons != NULL, FALSE);
	return save_single(self, WARDEN_KEY, "wagons", WAGONS_SECTION_VERSION, wagons, error);
}
