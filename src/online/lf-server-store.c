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
 *     format 4: (U16.2) document step 3 -> 4 adds "social" v1 {friends
 *               a{s(us)}, ignored a{ss}, channels as} and "moderation"
 *               v1 {muted-until x, mute-reason s, muted-by s, kicks u}
 *   realm record, format 4: (U16.2) document step 3 -> 4 adds
 *               "reports" v1 {next t, open at}
 *   report record (U16.2, from format 4): "report" v1 {reporter s,
 *               reporter-display s, target s, target-display s, reason s,
 *               room s, context as, created x, status s, closed-by s}
 *   groups record (U16.3, new in format 3)
 *     format 3: "groups" v1 {next-id t, groups aa{sv}}
 *     format 4: document step 3 -> 4, the groups section unchanged
 *   character, mailbox, room, world, cloud and cloud-part records
 *   (U17.1, new in format 3; M17's integration: document step 3 -> 4
 *   with no section change, like the groups record's)
 *     "character" v1: the development layout of U17.1 (no renown, no
 *               worn items); v2 adds renown i (earned back from the
 *               kills and deaths) and equipped at
 *     "character" v3 adds skills ay (35, CHARACTER_DEFAULT_SKILL each
 *               for a v2 character)
 *     "character" v4 (M18 integration) adds materials a{sx} (the realm
 *               character's materials by crafting resource) and
 *               crafts-imported b (v3: none, FALSE)
 *     "character" v5 (M19 U19.2) adds the PvP tally (honor, pvp-kills,
 *               pvp-deaths, duels-won, duels-lost, matches-won,
 *               matches-lost, matches-drawn: u) and titles as (v4: zero,
 *               none)
 *     "character" v6 (M19 U19.4; v4 on its branch) adds content a{sv},
 *               the big content's ledger (sigils, Firmament, lockouts,
 *               clears; the empty ledger for a v5 character)
 *     "inventory" v1, "mailbox" v1, "receipts" v1
 *     "progress" v1 (the gaps unit, a new section of the character
 *               record): skill-uses aq (35, the uses tallied towards
 *               each skill's next point on the server); a record
 *               without it has tallied nothing
 *     "spirit" v1 (the gaps unit G5, a new section of the character
 *               record): the realm's WoW style death: state s, serial u,
 *               killer s, corpse (sddd), home (sddd), home-map (ii),
 *               home-name s, home-kind s, offer-from s, offer-name s,
 *               offer-until x, sick-until x, sick-attributes u,
 *               risen-serial u, risen s; a record without it holds a
 *               living character
 *     "guilds" v1 (the gaps unit G4, a new section of the character
 *               record): version u (the guilds import's layout, 0 for
 *               none), entries a(sus) (guild, rank, rank title); a
 *               record without it never imported its guilds
 *     "vault" v1 (the gaps unit G4, a new section of the character
 *               record): items a(tsyuay) (the bank vault, as the
 *               inventory's), done as (the last vault moves' intents);
 *               a record without it keeps nothing in a vault
 *     "ship" v1 (the gaps pass G1, a new section of the character
 *               record): owned b (the game's ship), imported x (when it
 *               was brought, once); a record without it never brought one
 *     "memory" v2: doors a(ubu) with the lock level (v1: a(ub), the
 *               plan's lock: LF_SERVER_MEMORY_PLAN_LOCK)
 *     "memory" v3 (U17.5) adds places a(uddddu): where each living foe
 *               stood (id, x y z, yaw) and its spell points (v2: empty,
 *               every foe at its plan's place with full spell points)
 *     "clock" v2: weather-day x and weather ay (the realm's climate
 *               weathers; v1 had none: -1 and empty)
 *               "raids" v1 (M19 U19.3: the raids' boss timers, weekly lockouts,
 *               mounts won; new in the world record, a record without it loads
 *               with the defaults); v2 adds towns a(saiut) (the damage of lost
 *               raids) and owed a(sia(ss)as) (rewards of players away), both
 *               empty for a v1 section
 *   cloud records (U17.1)
 *     "cloud" v1 {slots aa{sv}}: each slot a whole save file of the
 *               game (zlib) inline; v2 keeps the save in "cloud-part"
 *               records (parts u, generation t, size u; parts 0: still
 *               inline as v1)
 *     "part" v1 {data ay}: up to LF_SERVER_CLOUD_PART bytes of a save
 *   format 5 (M18 U18.1, the market): realm document step 4 -> 5 adds
 *               "market" v1 {next-lot t, next-item t, next-trade t};
 *               every other kind takes a document step 4 -> 5 that
 *               changes no section
 *   house record (M18 U18.1, from format 5): "house" v1 {id s,
 *               region i}, "listings" v1 {entries aa{sv}}, "history" v1
 *               {kinds a{sv}: kind -> a(xx) price and time}; v2 (the
 *               gaps unit) a(xxs): price, time and the buyer's name
 *               ("" for a sale the step 1 -> 2 converted); listings
 *               v2 (the gaps unit, G4) gives each entry "units" u and
 *               "sold" u (a bulk listing's units left and sold; v1
 *               entries are lots: 0 and 0); "orders" v1 (G4, new, no
 *               step) {entries aa{sv}: the standing buy orders, fills
 *               aa{sv}: the sales into them in progress}
 *   deliveries record (M18 U18.1, from format 5; U18.1 called it
 *               "mailbox", which M17's mail already was): "mailbox" v1
 *               {next t, entries aa{sv}}, the market's deliveries and
 *               trade escrow of an account
 *   format 6 (M18 U18.2, crafting): realm document step 5 -> 6 adds
 *               "crafting" v1 {pending as: the accounts with crafts to
 *               finish}; every other kind a step that changes nothing
 *   crafter record (U18.2, from format 6): "professions" v1 {state a{sv},
 *               journal aa{sv}, gathered a{sx}}
 *   board record (U18.2, from format 6): "orders" v1 {entries aa{sv}}
 *   format 7 (M18 U18.3, the estate): realm document step 6 -> 7 adds
 *               "estate" v1 {week t, sweeps t, businesses as}; account
 *               document step 6 -> 7 adds "estate" v1 {inbox a(sx),
 *               earned x} (the income paid while the player was away);
 *               every other kind a step that changes nothing
 *   business record (U18.3, from format 7): "business" v1
 *   warden record (U18.3, from format 7): "wagons" v1; v2 (the M18
 *               integration) gives each wagon its cargo aa{sv}, the last
 *               takes from it ("taken" aa{sv}) and "next-cargo" t, and
 *               the section "returned" a{sv} (an account's last cargo
 *               handed back); v1 wagons held nothing; v3 (the
 *               gaps unit) lets a cargo entry be coins ("gold" x
 *               instead of "item"); a v2 list held items only
 *   format 8 (M19 U19.1, the group finder): every kind a step that
 *               changes nothing
 *   finder record (U19.1, from format 8)
 *     "queue" v1 {tickets a(sxa(suu)), activities a(syiius)}: the
 *               queued (and proposed) tickets with their ages
 *     "instances" v1 {table (ta(tsuxas)), extra a(tsuubba{su}a{ss})}:
 *               LrgMmoInstances' table without bots, and per instance
 *               its tag, objective, progress and roles
 *     "completions" v1 {accounts a{su}, formed t, next-proposal u}
 *   format 9 (M19 U19.2, player against player): every kind a step that
 *               changes nothing
 *   pvp record (U19.2, from format 9)
 *     "season" v1 {number u, started x, ends x, next-match t, history
 *               aa{sv}}; v2 adds deserters a(sx) and duel-blocks as (v1:
 *               none)
 *   format 10 (the gaps unit, unique display names): realm document
 *               step 9 -> 10 adds "names" v1 {owners a{ss}: a display
 *               name folded (g_utf8_casefold) -> the account holding it,
 *               empty after the step}; every other kind a step that
 *               changes nothing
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
	G_DEFINE_ENUM_VALUE(LF_SERVER_RECORD_REPORT, "report"),
	G_DEFINE_ENUM_VALUE(LF_SERVER_RECORD_GROUPS, "groups"),
	G_DEFINE_ENUM_VALUE(LF_SERVER_RECORD_MOD, "mod"),
	G_DEFINE_ENUM_VALUE(LF_SERVER_RECORD_CHARACTER, "character"),
	G_DEFINE_ENUM_VALUE(LF_SERVER_RECORD_MAILBOX, "mailbox"),
	G_DEFINE_ENUM_VALUE(LF_SERVER_RECORD_ROOM, "room"),
	G_DEFINE_ENUM_VALUE(LF_SERVER_RECORD_WORLD, "world"),
	G_DEFINE_ENUM_VALUE(LF_SERVER_RECORD_CLOUD, "cloud"),
	G_DEFINE_ENUM_VALUE(LF_SERVER_RECORD_CLOUD_PART, "cloud-part"),
	G_DEFINE_ENUM_VALUE(LF_SERVER_RECORD_HOUSE, "house"),
	G_DEFINE_ENUM_VALUE(LF_SERVER_RECORD_DELIVERIES, "deliveries"),
	G_DEFINE_ENUM_VALUE(LF_SERVER_RECORD_CRAFTER, "crafter"),
	G_DEFINE_ENUM_VALUE(LF_SERVER_RECORD_BOARD, "board"),
	G_DEFINE_ENUM_VALUE(LF_SERVER_RECORD_BUSINESS, "business"),
	G_DEFINE_ENUM_VALUE(LF_SERVER_RECORD_WARDEN, "warden"),
	G_DEFINE_ENUM_VALUE(LF_SERVER_RECORD_FINDER, "finder"),
	G_DEFINE_ENUM_VALUE(LF_SERVER_RECORD_PVP, "pvp"))

/* current section versions */
#define REALM_SECTION_VERSION    (3)
#define STATS_SECTION_VERSION    (1)
#define PROFILE_SECTION_VERSION  (3)
#define SETTINGS_SECTION_VERSION (1)
/* U16.2 */
#define SOCIAL_SECTION_VERSION     (1)
#define MODERATION_SECTION_VERSION (1)
#define REPORTS_SECTION_VERSION    (1)
#define REPORT_SECTION_VERSION     (1)
/* U16.3 */
#define GROUPS_SECTION_VERSION     (1)
/* U17.1 */
#define CHARACTER_SECTION_VERSION (6)
#define INVENTORY_SECTION_VERSION (1)
#define MAILBOX_SECTION_VERSION   (1)
#define MEMORY_SECTION_VERSION    (3)
#define CLOCK_SECTION_VERSION     (2)
#define RECEIPTS_SECTION_VERSION  (1)
#define CLOUD_SECTION_VERSION     (2)
#define PART_SECTION_VERSION      (1)
/* M18 (U18.1) */
#define MARKET_SECTION_VERSION     (1)
#define HOUSE_SECTION_VERSION      (1)
#define LISTINGS_SECTION_VERSION   (2)   /* 2: the gaps unit (G4) */
#define HISTORY_SECTION_VERSION    (2)
#define DELIVERIES_SECTION_VERSION (1)
/* the gaps unit (G4): a house's buy orders (new section: no step) */
#define HOUSE_ORDERS_SECTION_VERSION (1)
/* M18 (U18.2) */
#define CRAFTING_SECTION_VERSION    (1)
#define PROFESSIONS_SECTION_VERSION (1)
#define ORDERS_SECTION_VERSION      (1)
/* M18 (U18.3): the realm's and an account's "estate", a business, the warden */
#define ESTATE_SECTION_VERSION      (1)
/* the gaps unit: the realm's index of display names */
#define NAMES_SECTION_VERSION       (1)
#define BUSINESS_SECTION_VERSION    (1)
#define WAGONS_SECTION_VERSION      (3)   /* 3: the gaps unit */
/* M19 (U19.1): the group finder */
#define QUEUE_SECTION_VERSION       (1)
#define INSTANCES_SECTION_VERSION   (1)
#define COMPLETIONS_SECTION_VERSION (1)
/* M19 (U19.2): player against player */
#define SEASON_SECTION_VERSION      (2)
/* M19 (U19.3): the world record's raids */
#define RAIDS_SECTION_VERSION       (2)
/* M19 integration: the world record's big content runs and gates (new: no step) */
#define CONTENT_RUNS_SECTION_VERSION (1)

/* how many record kinds there are (the migrators' table) */
#define RECORD_KINDS ((guint)LF_SERVER_RECORD_PVP + 1)
/* the gaps unit (M15 .. M17): a new section of the character record */
#define PROGRESS_SECTION_VERSION  (1)
/* the gaps unit G5: a new section of the character record */
#define SPIRIT_SECTION_VERSION    (1)
/* the gaps unit (G4): Daggerfall's guilds of the character record (new: no step) */
#define GUILDS_SECTION_VERSION    (1)
/* the gaps unit (G4): the bank vault of the character record (new: no step) */
#define VAULT_SECTION_VERSION     (1)
/* the gaps pass G1: the ship a character brought (new: no step) */
#define SHIP_SECTION_VERSION      (1)

#define REALM_KEY "librefall/realm"
#define ACCOUNT_KEY_PREFIX "librefall/account/"
#define REPORT_KEY_PREFIX "librefall/report/"
#define GROUPS_KEY "librefall/groups"
#define MOD_KEY_PREFIX "librefall/mod/"
/* M18 (U18.1); the deliveries kept U18.1's key */
#define HOUSE_KEY_PREFIX "librefall/house/"
#define DELIVERIES_KEY_PREFIX "librefall/mailbox/"
/* M18 (U18.2) */
#define CRAFTER_KEY_PREFIX "librefall/crafter/"
#define BOARD_KEY_PREFIX "librefall/board/"
/* M18 (U18.3) */
#define BUSINESS_KEY_PREFIX "librefall/business/"
#define WARDEN_KEY "librefall/warden"
/* M19 (U19.1) */
#define FINDER_KEY "librefall/finder"
/* M19 (U19.2) */
#define PVP_KEY "librefall/pvp"

/* object data: the realm section last read or written, which a report's
 * bookkeeping writes back beside the reports section */
#define REALM_CACHE_KEY "lf-server-store-realm"

/* the sections of an account record besides the profile, in order */
static const gchar * const account_extras[] = { "settings", "social", "moderation", "estate", NULL };

struct _LfServerStore {
	GObject      parent_instance;
	LrgMmoStore *store;        /* owned */
	gchar       *location;
	GHashTable  *revisions;    /* key -> guint64*: the revision last read or written */
	GVariant    *stats;        /* the realm's stats section, after load_realm */
	GVariant    *reports;      /* the realm's reports section, after load_realm */
	GHashTable  *accounts;     /* account -> GHashTable (section -> GVariant) of its record */
	GHashTable  *realm_extra;  /* realm section name -> GVariant: the services' sections (M18) */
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

/* ------------------------------------------------------------------ */
/* U16.2: the sections of format 4 and their defaults                 */

/* "social" v1: nobody befriended or ignored, the realm and trade
 * channels joined */
static GVariant *
default_social(void)
{
	GVariantDict dict;
	static const gchar * const channels[] = { "realm", "trade", NULL };

	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert_value(&dict, "friends", g_variant_new_array(G_VARIANT_TYPE("{s(us)}"),
	                                                                  NULL, 0));
	g_variant_dict_insert_value(&dict, "ignored", g_variant_new_array(G_VARIANT_TYPE("{ss}"),
	                                                                  NULL, 0));
	g_variant_dict_insert_value(&dict, "channels", g_variant_new_strv(channels, -1));
	return g_variant_dict_end(&dict);
}

/* "moderation" v1: not muted, never kicked */
static GVariant *
default_moderation(void)
{
	GVariantDict dict;

	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "muted-until", "x", (gint64)0);
	g_variant_dict_insert(&dict, "mute-reason", "s", "");
	g_variant_dict_insert(&dict, "muted-by", "s", "");
	g_variant_dict_insert(&dict, "kicks", "u", (guint32)0);
	return g_variant_dict_end(&dict);
}

/* an account's "estate" v1 before anything was paid to it (M18 U18.3) */
static GVariant *
default_account_estate(void)
{
	GVariantDict dict;

	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert_value(&dict, "inbox", g_variant_new_array(G_VARIANT_TYPE("(sx)"), NULL, 0));
	g_variant_dict_insert(&dict, "earned", "x", (gint64)0);
	return g_variant_dict_end(&dict);
}

/* the realm's "reports" v1: none yet */
static GVariant *
default_reports(void)
{
	GVariantDict dict;

	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "next", "t", (guint64)1);
	g_variant_dict_insert_value(&dict, "open", g_variant_new_array(G_VARIANT_TYPE_UINT64, NULL, 0));
	return g_variant_dict_end(&dict);
}

/* the default of an account section, floating; NULL for an unknown one */
static GVariant *
default_account_section(const gchar *section)
{
	if (g_strcmp0(section, "settings") == 0)
		return g_variant_new_array(G_VARIANT_TYPE("{sv}"), NULL, 0);
	if (g_strcmp0(section, "social") == 0)
		return default_social();
	if (g_strcmp0(section, "moderation") == 0)
		return default_moderation();
	if (g_strcmp0(section, "estate") == 0)
		return default_account_estate();
	return NULL;
}

static guint32
account_section_version(const gchar *section)
{
	if (g_strcmp0(section, "profile") == 0)
		return PROFILE_SECTION_VERSION;
	if (g_strcmp0(section, "settings") == 0)
		return SETTINGS_SECTION_VERSION;
	if (g_strcmp0(section, "social") == 0)
		return SOCIAL_SECTION_VERSION;
	if (g_strcmp0(section, "moderation") == 0)
		return MODERATION_SECTION_VERSION;
	if (g_strcmp0(section, "estate") == 0)
		return ESTATE_SECTION_VERSION;
	return 0;
}

/* realm format 3 -> 4: the reports to the staff */
static gboolean
realm_document_3_to_4(
	LrgSaveDocument  *document,
	gpointer          user_data,
	GError          **error
){
	(void)user_data;
	(void)error;
	if (!lrg_save_document_has_section(document, "reports"))
		lrg_save_document_set_section(document, "reports", default_reports(),
		                              REPORTS_SECTION_VERSION);
	return TRUE;
}

/* groups format 3 -> 4: the groups section is unchanged (format 4 is
 * U16.2's social sections of the account and realm records) */
static gboolean
groups_document_3_to_4(
	LrgSaveDocument  *document,
	gpointer          user_data,
	GError          **error
){
	(void)user_data;
	if (!lrg_save_document_has_section(document, "groups"))
		return step_failed(error, "groups format 3 without its groups section");
	return TRUE;
}

/* U17.1's records format 3 -> 4 (M17's integration): their sections are
 * unchanged (U17.1 wrote them at format 3 on its branch, before M16's
 * format 4); @user_data names the section the record cannot lack */
static gboolean
world_document_3_to_4(
	LrgSaveDocument  *document,
	gpointer          user_data,
	GError          **error
){
	const gchar *section;

	section = (const gchar *)user_data;
	if (!lrg_save_document_has_section(document, section))
		return step_failed(error, "format 3 record without its main section");
	return TRUE;
}

/* account format 3 -> 4: friends, ignores and channels; the mute */
static gboolean
account_document_3_to_4(
	LrgSaveDocument  *document,
	gpointer          user_data,
	GError          **error
){
	(void)user_data;
	if (!lrg_save_document_has_section(document, "profile"))
		return step_failed(error, "account format 3 without its profile");
	if (!lrg_save_document_has_section(document, "social"))
		lrg_save_document_set_section(document, "social", default_social(),
		                              SOCIAL_SECTION_VERSION);
	if (!lrg_save_document_has_section(document, "moderation"))
		lrg_save_document_set_section(document, "moderation", default_moderation(),
		                              MODERATION_SECTION_VERSION);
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
/* Steps: character record (U17.1)                                    */

/*
 * character v1 -> v2: renown and the worn items.  A v1 character earned
 * no renown on record; it gets what the v2 rules would have given it for
 * the same history (a point per kill, five less per death, never below
 * zero), and wears nothing until the player equips again.
 */
static GVariant *
character_section_1_to_2(
	GVariant  *state,
	gpointer   user_data,
	GError   **error
){
	g_autoptr(GVariant) with_renown = NULL;
	guint32 kills;
	guint32 deaths;
	gint64 renown;

	(void)user_data;
	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT)) {
		step_failed(error, "character v1 is not a dictionary");
		return NULL;
	}
	if (!g_variant_lookup(state, "kills", "u", &kills))
		kills = 0;
	if (!g_variant_lookup(state, "deaths", "u", &deaths))
		deaths = 0;
	renown = (gint64)kills - 5 * (gint64)deaths;
	if (renown < 0)
		renown = 0;
	if (renown > G_MAXINT32)
		renown = G_MAXINT32;
	with_renown = dict_set(state, "renown", g_variant_new_int32((gint32)renown));
	return dict_set(with_renown, "equipped", g_variant_new_array(G_VARIANT_TYPE_UINT64, NULL, 0));
}

/*
 * character v2 -> v3: the skills (lock picking on the server, M17).  A v2
 * character's skills were never on record: each of the 35 becomes
 * CHARACTER_DEFAULT_SKILL, what a new realm character has; an import
 * (once per account) or later play raises them.
 */
static GVariant *
character_section_2_to_3(
	GVariant  *state,
	gpointer   user_data,
	GError   **error
){
	guint8 skills[LF_WORLD_SKILLS];

	(void)user_data;
	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT)) {
		step_failed(error, "character v2 is not a dictionary");
		return NULL;
	}
	memset(skills, LF_SERVER_CHARACTER_DEFAULT_SKILL, sizeof(skills));
	return dict_set(state, "skills", g_variant_new_fixed_array(G_VARIANT_TYPE_BYTE, skills,
	                                                           LF_WORLD_SKILLS, 1));
}

/* character v3 -> v4 (M18 integration): the realm character's materials,
 * none, and its crafts not yet imported */
static GVariant *
character_section_3_to_4(
	GVariant  *state,
	gpointer   user_data,
	GError   **error
){
	g_autoptr(GVariant) with_materials = NULL;

	(void)user_data;
	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT)) {
		step_failed(error, "character v3 is not a dictionary");
		return NULL;
	}
	with_materials = dict_set(state, "materials", g_variant_new_array(G_VARIANT_TYPE("{sx}"), NULL, 0));
	return dict_set(with_materials, "crafts-imported", g_variant_new_boolean(FALSE));
}

/*
 * character v4 -> v5 (M19 U19.2; v3 -> v4 on its branch): the PvP tally
 * and titles.  A v4 character never fought another player on record:
 * everything starts at zero.
 */
static GVariant *
character_section_4_to_5(
	GVariant  *state,
	gpointer   user_data,
	GError   **error
){
	static const gchar *const counters[] = { "honor", "pvp-kills", "pvp-deaths", "duels-won",
	                                         "duels-lost", "matches-won", "matches-lost",
	                                         "matches-drawn", NULL };
	g_autoptr(GVariant) current = NULL;
	guint i;

	(void)user_data;
	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT)) {
		step_failed(error, "character v4 is not a dictionary");
		return NULL;
	}
	current = g_variant_ref(state);
	for (i = 0; counters[i] != NULL; i++) {
		GVariant *next;

		next = dict_set(current, counters[i], g_variant_new_uint32(0));
		g_variant_unref(current);
		current = next;
	}
	return dict_set(current, "titles", g_variant_new_strv(NULL, 0));
}

/*
 * season v1 -> v2 (U19.2): the deserters still waiting and the players
 * refusing duels were runtime state in v1: nobody is either after the
 * step (the waits of a v1 server's deserters were lost with it).
 */
static GVariant *
season_section_1_to_2(
	GVariant  *state,
	gpointer   user_data,
	GError   **error
){
	g_autoptr(GVariant) with_deserters = NULL;

	(void)user_data;
	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT)) {
		step_failed(error, "season v1 is not a dictionary");
		return NULL;
	}
	with_deserters = dict_set(state, "deserters", g_variant_new_array(G_VARIANT_TYPE("(sx)"), NULL, 0));
	return dict_set(with_deserters, "duel-blocks", g_variant_new_strv(NULL, 0));
}

/*
 * character v5 -> v6 (M19 U19.4; v3 -> v4 on its branch): the big
 * content's standing.  A v5 character has earned no sigils, no Firmament points and has no
 * lockouts: its "content" is the empty ledger, whose layout is the
 * ledger's own (lf_content_ledger_save_state()), so nothing else of the
 * character changes.
 */
static GVariant *
character_section_5_to_6(
	GVariant  *state,
	gpointer   user_data,
	GError   **error
){
	g_autoptr(LfContentLedger) ledger = NULL;

	(void)user_data;
	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT)) {
		step_failed(error, "character v5 is not a dictionary");
		return NULL;
	}
	ledger = lf_content_ledger_new(lf_content_catalogue_get_builtin());
	{
		/* a full reference: dict_set() takes its own */
		g_autoptr(GVariant) content = lf_content_ledger_save_state(ledger);

		return dict_set(state, "content", content);
	}
}

/* ------------------------------------------------------------------ */
/* Steps: room and world records (U17.1)                              */

/*
 * memory v1 -> v2: each remembered door gains its lock level.  v1 knew
 * open or shut only (a locked door stayed locked): the lock becomes
 * LF_SERVER_MEMORY_PLAN_LOCK, "the plan's", which is what v1 meant.
 */
static GVariant *
memory_section_1_to_2(
	GVariant  *state,
	gpointer   user_data,
	GError   **error
){
	g_autoptr(GVariant) doors = NULL;
	GVariantBuilder converted;
	GVariantIter iter;
	guint32 id;
	gboolean open;

	(void)user_data;
	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT)) {
		step_failed(error, "memory v1 is not a dictionary");
		return NULL;
	}
	doors = g_variant_lookup_value(state, "doors", NULL);
	if (doors != NULL && !g_variant_is_of_type(doors, G_VARIANT_TYPE("a(ub)"))) {
		step_failed(error, "memory v1 doors are not a(ub)");
		return NULL;
	}
	g_variant_builder_init(&converted, G_VARIANT_TYPE("a(ubu)"));
	if (doors != NULL) {
		g_variant_iter_init(&iter, doors);
		while (g_variant_iter_next(&iter, "(ub)", &id, &open))
			g_variant_builder_add(&converted, "(ubu)", id, open,
			                      (guint32)LF_SERVER_MEMORY_PLAN_LOCK);
	}
	return dict_set(state, "doors", g_variant_builder_end(&converted));
}

/*
 * memory v2 -> v3 (U17.5): the living foes' places and spell points.
 * v2 put every foe back at its plan's place when the room woke: an empty
 * "places" says exactly that.
 */
static GVariant *
memory_section_2_to_3(
	GVariant  *state,
	gpointer   user_data,
	GError   **error
){
	g_autoptr(GVariant) doors = NULL;

	(void)user_data;
	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT)) {
		step_failed(error, "memory v2 is not a dictionary");
		return NULL;
	}
	doors = g_variant_lookup_value(state, "doors", NULL);
	if (doors != NULL && !g_variant_is_of_type(doors, G_VARIANT_TYPE("a(ubu)"))) {
		step_failed(error, "memory v2 doors are not a(ubu)");
		return NULL;
	}
	return dict_set(state, "places", g_variant_new_array(G_VARIANT_TYPE("(uddddu)"), NULL, 0));
}

/*
 * clock v1 -> v2: the realm's weather (M17).  v1 kept none: the day is
 * -1 and the slots empty, so the server rolls the current day's weather
 * when it starts.
 */
static GVariant *
clock_section_1_to_2(
	GVariant  *state,
	gpointer   user_data,
	GError   **error
){
	g_autoptr(GVariant) with_day = NULL;

	(void)user_data;
	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT)) {
		step_failed(error, "clock v1 is not a dictionary");
		return NULL;
	}
	with_day = dict_set(state, "weather-day", g_variant_new_int64(-1));
	return dict_set(with_day, "weather", g_variant_new_fixed_array(G_VARIANT_TYPE_BYTE, NULL, 0, 1));
}

/*
 * raids v1 -> v2 (M19 U19.3): the damage raided towns carry and the
 * rewards owed to players who were away.  v1 kept neither: both start
 * empty.  A v1 section that names either was never written: refused.
 */
static GVariant *
raids_section_1_to_2(
	GVariant  *state,
	gpointer   user_data,
	GError   **error
){
	g_autoptr(GVariant) with_towns = NULL;
	g_autoptr(GVariant) towns = NULL;
	g_autoptr(GVariant) owed = NULL;

	(void)user_data;
	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT)) {
		step_failed(error, "raids v1 is not a dictionary");
		return NULL;
	}
	towns = g_variant_lookup_value(state, "towns", NULL);
	owed = g_variant_lookup_value(state, "owed", NULL);
	if (towns != NULL || owed != NULL) {
		step_failed(error, "raids v1 cannot hold towns or owed rewards");
		return NULL;
	}
	with_towns = dict_set(state, "towns", g_variant_new_array(G_VARIANT_TYPE("(saiut)"), NULL, 0));
	return dict_set(with_towns, "owed", g_variant_new_array(G_VARIANT_TYPE("(sia(ss)as)"), NULL, 0));
}

/*
 * cloud v1 -> v2: a cloud save lives in part records (a store record
 * holds a MiB at most).  A v1 slot held its save inline in "data": the
 * step keeps it there and says so ("parts" 0, "generation" 0); the
 * server reads either and writes parts the next time it writes the slot.
 */
static GVariant *
cloud_section_1_to_2(
	GVariant  *state,
	gpointer   user_data,
	GError   **error
){
	g_autoptr(GVariant) slots = NULL;
	GVariantBuilder converted;
	GVariantIter iter;
	GVariant *entry;

	(void)user_data;
	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT)) {
		step_failed(error, "cloud v1 is not a dictionary");
		return NULL;
	}
	slots = g_variant_lookup_value(state, "slots", NULL);
	if (slots != NULL && !g_variant_is_of_type(slots, G_VARIANT_TYPE("aa{sv}"))) {
		step_failed(error, "cloud v1 slots are not aa{sv}");
		return NULL;
	}
	g_variant_builder_init(&converted, G_VARIANT_TYPE("aa{sv}"));
	if (slots != NULL) {
		g_variant_iter_init(&iter, slots);
		while ((entry = g_variant_iter_next_value(&iter)) != NULL) {
			g_autoptr(GVariant) owned = entry;
			g_autoptr(GVariant) data = NULL;
			GVariantDict dict;

			data = g_variant_lookup_value(owned, "data", G_VARIANT_TYPE_BYTESTRING);
			g_variant_dict_init(&dict, owned);
			g_variant_dict_insert(&dict, "parts", "u", 0u);
			g_variant_dict_insert(&dict, "generation", "t", (guint64)0);
			g_variant_dict_insert(&dict, "size", "u",
			                      (guint32)(data != NULL ? g_variant_get_size(data) : 0));
			g_variant_builder_add_value(&converted, g_variant_dict_end(&dict));
		}
	}
	return dict_set(state, "slots", g_variant_builder_end(&converted));
}

/* ------------------------------------------------------------------ */
/* M18: the formats after M17's 4                                     */

/* the market's id counters, as a new realm and step 4 -> 5 give them */
static GVariant *
new_market_section(void)
{
	GVariantDict market;

	g_variant_dict_init(&market, NULL);
	g_variant_dict_insert(&market, "next-lot", "t", (guint64)1);
	g_variant_dict_insert(&market, "next-item", "t", (guint64)1);
	g_variant_dict_insert(&market, "next-trade", "t", (guint64)1);
	return g_variant_dict_end(&market);
}

/* realm format 4 -> 5 (M18 U18.1): the market's id counters */
static gboolean
realm_document_4_to_5(
	LrgSaveDocument  *document,
	gpointer          user_data,
	GError          **error
){
	(void)user_data;
	(void)error;
	if (!lrg_save_document_has_section(document, "market"))
		lrg_save_document_set_section(document, "market", new_market_section(),
		                              MARKET_SECTION_VERSION);
	return TRUE;
}

/* the realm's crafting section: no account has crafts to finish */
static GVariant *
new_crafting_section(void)
{
	GVariantDict crafting;

	g_variant_dict_init(&crafting, NULL);
	g_variant_dict_insert_value(&crafting, "pending", g_variant_new_strv(NULL, 0));
	return g_variant_dict_end(&crafting);
}

/* realm format 5 -> 6 (M18 U18.2): the accounts with crafts to finish */
static gboolean
realm_document_5_to_6(
	LrgSaveDocument  *document,
	gpointer          user_data,
	GError          **error
){
	(void)user_data;
	(void)error;
	if (!lrg_save_document_has_section(document, "crafting"))
		lrg_save_document_set_section(document, "crafting", new_crafting_section(),
		                              CRAFTING_SECTION_VERSION);
	return TRUE;
}

/* the realm's estate section (M18 U18.3): the business week, the
 * sweeps, the businesses */
static GVariant *
new_realm_estate_section(void)
{
	GVariantDict dict;

	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "week", "t", (guint64)0);
	g_variant_dict_insert(&dict, "sweeps", "t", (guint64)0);
	g_variant_dict_insert_value(&dict, "businesses", g_variant_new_strv(NULL, 0));
	return g_variant_dict_end(&dict);
}

/* realm format 6 -> 7 (M18 U18.3): the estate's clock and businesses */
static gboolean
realm_document_6_to_7(
	LrgSaveDocument  *document,
	gpointer          user_data,
	GError          **error
){
	(void)user_data;
	(void)error;
	if (!lrg_save_document_has_section(document, "estate"))
		lrg_save_document_set_section(document, "estate", new_realm_estate_section(),
		                              ESTATE_SECTION_VERSION);
	return TRUE;
}

/*
 * realm format 9 -> 10 (the gaps unit): the index of display names,
 * empty: every account claims its name at its next log-in (the first of
 * a shared name to log in keeps it, the others get a numeric suffix)
 */
static gboolean
realm_document_9_to_10(
	LrgSaveDocument  *document,
	gpointer          user_data,
	GError          **error
){
	GVariantDict dict;

	(void)user_data;
	(void)error;
	if (!lrg_save_document_has_section(document, "names")) {
		g_variant_dict_init(&dict, NULL);
		g_variant_dict_insert_value(&dict, "owners", g_variant_new_array(G_VARIANT_TYPE("{ss}"), NULL, 0));
		lrg_save_document_set_section(document, "names", g_variant_dict_end(&dict), NAMES_SECTION_VERSION);
	}
	return TRUE;
}

/* account format 6 -> 7 (M18 U18.3): the estate inbox, empty */
static gboolean
account_document_6_to_7(
	LrgSaveDocument  *document,
	gpointer          user_data,
	GError          **error
){
	(void)user_data;
	(void)error;
	if (!lrg_save_document_has_section(document, "estate"))
		lrg_save_document_set_section(document, "estate", default_account_estate(),
		                              ESTATE_SECTION_VERSION);
	return TRUE;
}

/* wagons v1 -> v2 (the M18 integration): every wagon holds no cargo yet
 * (v1's cargo stayed in the owner's game), nothing taken, nothing handed
 * back */
static GVariant *
wagons_section_1_to_2(
	GVariant  *state,
	gpointer   user_data,
	GError   **error
){
	g_autoptr(GVariant) wagons = NULL;
	g_autoptr(GVariant) with_wagons = NULL;
	GVariantBuilder converted;
	GVariantIter iter;
	GVariant *entry;

	(void)user_data;
	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT)) {
		step_failed(error, "wagons v1 is not a dictionary");
		return NULL;
	}
	wagons = g_variant_lookup_value(state, "wagons", NULL);
	if (wagons != NULL && !g_variant_is_of_type(wagons, G_VARIANT_TYPE("aa{sv}"))) {
		step_failed(error, "wagons v1: the wagons are not aa{sv}");
		return NULL;
	}
	g_variant_builder_init(&converted, G_VARIANT_TYPE("aa{sv}"));
	if (wagons != NULL) {
		g_variant_iter_init(&iter, wagons);
		while ((entry = g_variant_iter_next_value(&iter)) != NULL) {
			g_autoptr(GVariant) owned = entry;
			GVariantDict dict;

			g_variant_dict_init(&dict, owned);
			g_variant_dict_insert_value(&dict, "cargo", g_variant_new_array(G_VARIANT_TYPE_VARDICT, NULL, 0));
			g_variant_dict_insert_value(&dict, "taken", g_variant_new_array(G_VARIANT_TYPE_VARDICT, NULL, 0));
			g_variant_dict_insert(&dict, "next-cargo", "t", (guint64)1);
			g_variant_builder_add_value(&converted, g_variant_dict_end(&dict));
		}
	}
	with_wagons = dict_set(state, "wagons", g_variant_builder_end(&converted));
	return dict_set(with_wagons, "returned", g_variant_new_array(G_VARIANT_TYPE("{sv}"), NULL, 0));
}

/*
 * wagons v2 -> v3 (the gaps unit): a wagon's cargo may hold coins, an
 * entry with "gold" (x) instead of "item" (the owner's gold loaded into
 * it; M18 left the gold in a wagon the player's).  Every v2 entry is an
 * item, so the lists are kept as they are; the step checks the shape so
 * a broken section is refused with its name.
 */
static GVariant *
wagons_section_2_to_3(
	GVariant  *state,
	gpointer   user_data,
	GError   **error
){
	g_autoptr(GVariant) wagons = NULL;

	(void)user_data;
	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT)) {
		step_failed(error, "wagons v2 is not a dictionary");
		return NULL;
	}
	wagons = g_variant_lookup_value(state, "wagons", NULL);
	if (wagons != NULL && !g_variant_is_of_type(wagons, G_VARIANT_TYPE("aa{sv}"))) {
		step_failed(error, "wagons v2: the wagons are not aa{sv}");
		return NULL;
	}
	return g_variant_ref(state);
}

/*
 * history v1 -> v2 (the gaps unit): a house's price history keeps who
 * bought each sale (M18 kept prices, not buyers).  Every v1 sale (xx)
 * becomes (xxs) with an empty buyer: who bought it was never written.
 */
static GVariant *
history_section_1_to_2(
	GVariant  *state,
	gpointer   user_data,
	GError   **error
){
	g_autoptr(GVariant) kinds = NULL;
	GVariantBuilder converted;
	GVariantIter iter;
	const gchar *kind;
	GVariant *list;

	(void)user_data;
	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT)) {
		step_failed(error, "history v1 is not a dictionary");
		return NULL;
	}
	kinds = g_variant_lookup_value(state, "kinds", NULL);
	if (kinds == NULL)
		return g_variant_ref(state);
	if (!g_variant_is_of_type(kinds, G_VARIANT_TYPE_VARDICT)) {
		step_failed(error, "history v1: its kinds are not a{sv}");
		return NULL;
	}
	g_variant_builder_init(&converted, G_VARIANT_TYPE_VARDICT);
	g_variant_iter_init(&iter, kinds);
	while (g_variant_iter_next(&iter, "{&sv}", &kind, &list)) {
		GVariantBuilder sales;
		GVariantIter sale_iter;
		gint64 price;
		gint64 time;

		if (!g_variant_is_of_type(list, G_VARIANT_TYPE("a(xx)"))) {
			g_variant_unref(list);
			g_variant_builder_clear(&converted);
			step_failed(error, "history v1: a kind's sales are not a(xx)");
			return NULL;
		}
		g_variant_builder_init(&sales, G_VARIANT_TYPE("a(xxs)"));
		g_variant_iter_init(&sale_iter, list);
		while (g_variant_iter_next(&sale_iter, "(xx)", &price, &time))
			g_variant_builder_add(&sales, "(xxs)", price, time, "");
		g_variant_builder_add(&converted, "{sv}", kind, g_variant_builder_end(&sales));
		g_variant_unref(list);
	}
	return dict_set(state, "kinds", g_variant_builder_end(&converted));
}

/*
 * listings v1 -> v2 (the gaps unit, G4): a listing may be a bulk listing
 * sold by the unit.  Every v1 entry is an auction lot: "units" 0 (not
 * bulk) and "sold" 0.
 */
static GVariant *
listings_section_1_to_2(
	GVariant  *state,
	gpointer   user_data,
	GError   **error
){
	g_autoptr(GVariant) entries = NULL;
	GVariantBuilder converted;
	GVariantIter iter;
	GVariant *entry;

	(void)user_data;
	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT)) {
		step_failed(error, "listings v1 is not a dictionary");
		return NULL;
	}
	entries = g_variant_lookup_value(state, "entries", NULL);
	if (entries == NULL)
		return g_variant_ref(state);
	if (!g_variant_is_of_type(entries, G_VARIANT_TYPE("aa{sv}"))) {
		step_failed(error, "listings v1: its entries are not aa{sv}");
		return NULL;
	}
	g_variant_builder_init(&converted, G_VARIANT_TYPE("aa{sv}"));
	g_variant_iter_init(&iter, entries);
	while ((entry = g_variant_iter_next_value(&iter)) != NULL) {
		GVariantDict dict;

		g_variant_dict_init(&dict, entry);
		g_variant_dict_insert(&dict, "units", "u", (guint32)0);
		g_variant_dict_insert(&dict, "sold", "u", (guint32)0);
		g_variant_builder_add_value(&converted, g_variant_dict_end(&dict));
		g_variant_unref(entry);
	}
	return dict_set(state, "entries", g_variant_builder_end(&converted));
}

/* a format step of a record kind it did not change */
static gboolean
unchanged_document_step(
	LrgSaveDocument  *document,
	gpointer          user_data,
	GError          **error
){
	(void)document;
	(void)user_data;
	(void)error;
	return TRUE;
}

/* what the format step @from -> @from + 1 changed (from format 4 on) */
static const gchar *
format_change(guint from)
{
	switch (from) {
	case 4:
		return "the market, M18 U18.1";
	case 5:
		return "crafting, M18 U18.2";
	case 6:
		return "the estate, M18 U18.3";
	case 7:
		return "the group finder, M19 U19.1";
	case 8:
		return "player against player, M19 U19.2";
	case 9:
		return "unique display names, the gaps unit";
	default:
		return "a later layout";
	}
}

/*
 * add_unchanged_steps:
 * Registers the document steps of @kind_name's records for every format
 * from @first (at least 4: M17's integration wrote the earlier ones) to
 * the current one that is not in @changed (bit 1 << from: the kind has a
 * step of its own there).  Each changes no section: it only moves the
 * record to the next format.
 */
static gboolean
add_unchanged_steps(
	LrgSaveMigrator  *migrator,
	const gchar      *kind_name,
	guint             first,
	guint             changed,
	GError          **error
){
	guint from;

	for (from = MAX(first, 4u); from < LF_SERVER_STATE_FORMAT; from++) {
		g_autofree gchar *what = NULL;

		if ((changed & (1u << from)) != 0)
			continue;
		what = g_strdup_printf("%s: format %u (%s; no change to its sections)", kind_name,
		                       from + 1, format_change(from));
		if (!lrg_save_migrator_add_document_step(migrator, from, what, unchanged_document_step,
		                                         NULL, NULL, error))
			return FALSE;
	}
	return TRUE;
}

/* the first format a record kind exists in (older records of it are
 * refused, never guessed at); 0 for the kinds that convert from 1 */
static guint
kind_first_format(LfServerRecordKind kind)
{
	switch (kind) {
	case LF_SERVER_RECORD_HOUSE:
	case LF_SERVER_RECORD_DELIVERIES:
		return 5;
	case LF_SERVER_RECORD_CRAFTER:
	case LF_SERVER_RECORD_BOARD:
		return 6;
	case LF_SERVER_RECORD_BUSINESS:
	case LF_SERVER_RECORD_WARDEN:
		return 7;
	case LF_SERVER_RECORD_FINDER:
		return 8;
	case LF_SERVER_RECORD_PVP:
		return 9;
	case LF_SERVER_RECORD_REALM:
	case LF_SERVER_RECORD_ACCOUNT:
	case LF_SERVER_RECORD_REPORT:
	case LF_SERVER_RECORD_GROUPS:
	case LF_SERVER_RECORD_MOD:
	case LF_SERVER_RECORD_CHARACTER:
	case LF_SERVER_RECORD_MAILBOX:
	case LF_SERVER_RECORD_ROOM:
	case LF_SERVER_RECORD_WORLD:
	case LF_SERVER_RECORD_CLOUD:
	case LF_SERVER_RECORD_CLOUD_PART:
	default:
		return 0;
	}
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
		lrg_save_migrator_set_section_version(migrator, "reports", REPORTS_SECTION_VERSION);
		lrg_save_migrator_set_section_version(migrator, "market", MARKET_SECTION_VERSION);
		lrg_save_migrator_set_section_version(migrator, "crafting", CRAFTING_SECTION_VERSION);
		lrg_save_migrator_set_section_version(migrator, "estate", ESTATE_SECTION_VERSION);
		lrg_save_migrator_set_section_version(migrator, "names", NAMES_SECTION_VERSION);
		ok = lrg_save_migrator_add_document_step(migrator, 1,
		         "realm: format 2 changed account records only",
		         realm_document_1_to_2, NULL, NULL, &error) &&
		     lrg_save_migrator_add_document_step(migrator, 2,
		         "realm: the stats section (logins, peak players)",
		         realm_document_2_to_3, NULL, NULL, &error) &&
		     lrg_save_migrator_add_document_step(migrator, 3,
		         "realm: the reports section (U16.2)",
		         realm_document_3_to_4, NULL, NULL, &error) &&
		     lrg_save_migrator_add_document_step(migrator, 4,
		         "realm: the market's id counters (M18 U18.1)",
		         realm_document_4_to_5, NULL, NULL, &error) &&
		     lrg_save_migrator_add_document_step(migrator, 5,
		         "realm: the crafting section (M18 U18.2: accounts with crafts to finish)",
		         realm_document_5_to_6, NULL, NULL, &error) &&
		     lrg_save_migrator_add_document_step(migrator, 6,
		         "realm: the estate section (M18 U18.3: the business week, the businesses)",
		         realm_document_6_to_7, NULL, NULL, &error) &&
		     lrg_save_migrator_add_document_step(migrator, 9,
		         "realm: the index of display names (the gaps unit)",
		         realm_document_9_to_10, NULL, NULL, &error) &&
		     add_unchanged_steps(migrator, "realm", 4, (1u << 4) | (1u << 5) | (1u << 6) | (1u << 9), &error) &&
		     lrg_save_migrator_add_section_step(migrator, "realm", 1,
		         "realm: the message of the day",
		         realm_section_1_to_2, NULL, NULL, &error) &&
		     lrg_save_migrator_add_section_step(migrator, "realm", 2,
		         "realm: the entity counter and the protocol served",
		         realm_section_2_to_3, NULL, NULL, &error);
	} else if (kind == LF_SERVER_RECORD_REPORT) {
		/* reports began with format 4: nothing older exists */
		lrg_save_migrator_set_section_version(migrator, "report", REPORT_SECTION_VERSION);
		ok = add_unchanged_steps(migrator, "report", 4, 0, &error);
	} else if (kind == LF_SERVER_RECORD_GROUPS) {
		/* new in format 3 (U16.3) at version 1; format 4 (U16.2's
		 * social sections) did not change it: the step only moves a
		 * format 3 record to format 4.  A later layout adds its section
		 * step here */
		lrg_save_migrator_set_section_version(migrator, "groups", GROUPS_SECTION_VERSION);
		ok = lrg_save_migrator_add_document_step(migrator, 3,
		         "groups: format 4 (no change to the groups section)",
		         groups_document_3_to_4, NULL, NULL, &error) &&
		     add_unchanged_steps(migrator, "groups", 4, 0, &error);
	} else if (kind == LF_SERVER_RECORD_CHARACTER) {
		lrg_save_migrator_set_section_version(migrator, "character", CHARACTER_SECTION_VERSION);
		lrg_save_migrator_set_section_version(migrator, "inventory", INVENTORY_SECTION_VERSION);
		lrg_save_migrator_set_section_version(migrator, "progress", PROGRESS_SECTION_VERSION);
		lrg_save_migrator_set_section_version(migrator, "spirit", SPIRIT_SECTION_VERSION);
		lrg_save_migrator_set_section_version(migrator, "guilds", GUILDS_SECTION_VERSION);
		lrg_save_migrator_set_section_version(migrator, "vault", VAULT_SECTION_VERSION);
		lrg_save_migrator_set_section_version(migrator, "ship", SHIP_SECTION_VERSION);
		ok = lrg_save_migrator_add_document_step(migrator, 3,
		         "character: format 4 (no change to its sections)",
		         world_document_3_to_4, (gpointer)"character", NULL, &error) &&
		     lrg_save_migrator_add_section_step(migrator, "character", 1,
		         "character: renown and the worn items",
		         character_section_1_to_2, NULL, NULL, &error) &&
		     lrg_save_migrator_add_section_step(migrator, "character", 2,
		         "character: the skills",
		         character_section_2_to_3, NULL, NULL, &error) &&
		     lrg_save_migrator_add_section_step(migrator, "character", 3,
		         "character: the realm materials and the crafts import (M18)",
		         character_section_3_to_4, NULL, NULL, &error) &&
		     lrg_save_migrator_add_section_step(migrator, "character", 4,
		         "character: the PvP tally and titles (M19 U19.2)",
		         character_section_4_to_5, NULL, NULL, &error) &&
		     lrg_save_migrator_add_section_step(migrator, "character", 5,
		         "character: the big content's ledger (M19 U19.4)",
		         character_section_5_to_6, NULL, NULL, &error) &&
		     add_unchanged_steps(migrator, "character", 4, 0, &error);
	} else if (kind == LF_SERVER_RECORD_MAILBOX) {
		lrg_save_migrator_set_section_version(migrator, "mailbox", MAILBOX_SECTION_VERSION);
		ok = lrg_save_migrator_add_document_step(migrator, 3,
		         "mailbox: format 4 (no change to its section)",
		         world_document_3_to_4, (gpointer)"mailbox", NULL, &error) &&
		     add_unchanged_steps(migrator, "mailbox", 4, 0, &error);
	} else if (kind == LF_SERVER_RECORD_ROOM) {
		lrg_save_migrator_set_section_version(migrator, "memory", MEMORY_SECTION_VERSION);
		ok = lrg_save_migrator_add_document_step(migrator, 3,
		         "room: format 4 (no change to its section)",
		         world_document_3_to_4, (gpointer)"memory", NULL, &error) &&
		     lrg_save_migrator_add_section_step(migrator, "memory", 1,
		         "memory: the doors' lock levels",
		         memory_section_1_to_2, NULL, NULL, &error) &&
		     lrg_save_migrator_add_section_step(migrator, "memory", 2,
		         "memory: the foes' places and spell points",
		         memory_section_2_to_3, NULL, NULL, &error) &&
		     add_unchanged_steps(migrator, "room", 4, 0, &error);
	} else if (kind == LF_SERVER_RECORD_WORLD) {
		lrg_save_migrator_set_section_version(migrator, "clock", CLOCK_SECTION_VERSION);
		lrg_save_migrator_set_section_version(migrator, "receipts", RECEIPTS_SECTION_VERSION);
		/* M19 (U19.3): "raids" was new at version 1 (a world record from
		 * before has none); 2 adds the towns' damage and the owed rewards */
		lrg_save_migrator_set_section_version(migrator, "raids", RAIDS_SECTION_VERSION);
		lrg_save_migrator_set_section_version(migrator, "bigcontent", CONTENT_RUNS_SECTION_VERSION);
		ok = lrg_save_migrator_add_document_step(migrator, 3,
		         "world: format 4 (no change to its sections)",
		         world_document_3_to_4, (gpointer)"clock", NULL, &error) &&
		     lrg_save_migrator_add_section_step(migrator, "clock", 1,
		         "clock: the realm's weather",
		         clock_section_1_to_2, NULL, NULL, &error) &&
		     lrg_save_migrator_add_section_step(migrator, "raids", 1,
		         "raids: the towns' damage and the rewards owed to players away (M19)",
		         raids_section_1_to_2, NULL, NULL, &error) &&
		     add_unchanged_steps(migrator, "world", 4, 0, &error);
	} else if (kind == LF_SERVER_RECORD_CLOUD) {
		/* new at version 1; the saves inside convert with the game's own
		 * steps when they are fetched (lf-server-world.c) */
		lrg_save_migrator_set_section_version(migrator, "cloud", CLOUD_SECTION_VERSION);
		ok = lrg_save_migrator_add_document_step(migrator, 3,
		         "cloud: format 4 (no change to its section)",
		         world_document_3_to_4, (gpointer)"cloud", NULL, &error) &&
		     lrg_save_migrator_add_section_step(migrator, "cloud", 1,
		         "cloud: saves in part records (v1's inline saves are kept)",
		         cloud_section_1_to_2, NULL, NULL, &error) &&
		     add_unchanged_steps(migrator, "cloud", 4, 0, &error);
	} else if (kind == LF_SERVER_RECORD_CLOUD_PART) {
		lrg_save_migrator_set_section_version(migrator, "part", PART_SECTION_VERSION);
		ok = lrg_save_migrator_add_document_step(migrator, 3,
		         "cloud-part: format 4 (no change to its section)",
		         world_document_3_to_4, (gpointer)"part", NULL, &error) &&
		     add_unchanged_steps(migrator, "cloud-part", 4, 0, &error);
	} else if (kind == LF_SERVER_RECORD_HOUSE) {
		/* M18 (U18.1): begins at format 5 */
		lrg_save_migrator_set_section_version(migrator, "house", HOUSE_SECTION_VERSION);
		lrg_save_migrator_set_section_version(migrator, "listings", LISTINGS_SECTION_VERSION);
		lrg_save_migrator_set_section_version(migrator, "history", HISTORY_SECTION_VERSION);
		lrg_save_migrator_set_section_version(migrator, "orders", HOUSE_ORDERS_SECTION_VERSION);
		ok = add_unchanged_steps(migrator, "house", kind_first_format(kind), 0, &error) &&
		     lrg_save_migrator_add_section_step(migrator, "history", 1,
		         "history: the buyer of each sale (the gaps unit)",
		         history_section_1_to_2, NULL, NULL, &error) &&
		     lrg_save_migrator_add_section_step(migrator, "listings", 1,
		         "listings: units left and sold of a bulk listing (the gaps unit, G4)",
		         listings_section_1_to_2, NULL, NULL, &error);
	} else if (kind == LF_SERVER_RECORD_DELIVERIES) {
		lrg_save_migrator_set_section_version(migrator, "mailbox", DELIVERIES_SECTION_VERSION);
		ok = add_unchanged_steps(migrator, "deliveries", kind_first_format(kind), 0, &error);
	} else if (kind == LF_SERVER_RECORD_CRAFTER) {
		/* M18 (U18.2): begins at format 6 */
		lrg_save_migrator_set_section_version(migrator, "professions", PROFESSIONS_SECTION_VERSION);
		ok = add_unchanged_steps(migrator, "crafter", kind_first_format(kind), 0, &error);
	} else if (kind == LF_SERVER_RECORD_BOARD) {
		lrg_save_migrator_set_section_version(migrator, "orders", ORDERS_SECTION_VERSION);
		ok = add_unchanged_steps(migrator, "board", kind_first_format(kind), 0, &error);
	} else if (kind == LF_SERVER_RECORD_BUSINESS) {
		/* M18 (U18.3): begins at format 7 */
		lrg_save_migrator_set_section_version(migrator, "business", BUSINESS_SECTION_VERSION);
		ok = add_unchanged_steps(migrator, "business", kind_first_format(kind), 0, &error);
	} else if (kind == LF_SERVER_RECORD_WARDEN) {
		lrg_save_migrator_set_section_version(migrator, "wagons", WAGONS_SECTION_VERSION);
		ok = add_unchanged_steps(migrator, "warden", kind_first_format(kind), 0, &error) &&
		     lrg_save_migrator_add_section_step(migrator, "wagons", 1,
		         "wagons: the cargo the realm holds (the M18 integration)",
		         wagons_section_1_to_2, NULL, NULL, &error) &&
		     lrg_save_migrator_add_section_step(migrator, "wagons", 2,
		         "wagons: coins in the cargo (the gaps unit)",
		         wagons_section_2_to_3, NULL, NULL, &error);
	} else if (kind == LF_SERVER_RECORD_FINDER) {
		/* M19 (U19.1): begins at format 8 */
		lrg_save_migrator_set_section_version(migrator, "queue", QUEUE_SECTION_VERSION);
		lrg_save_migrator_set_section_version(migrator, "instances", INSTANCES_SECTION_VERSION);
		lrg_save_migrator_set_section_version(migrator, "completions", COMPLETIONS_SECTION_VERSION);
		ok = add_unchanged_steps(migrator, "finder", kind_first_format(kind), 0, &error);
	} else if (kind == LF_SERVER_RECORD_PVP) {
		/* M19 (U19.2): begins at format 9 */
		lrg_save_migrator_set_section_version(migrator, "season", SEASON_SECTION_VERSION);
		ok = add_unchanged_steps(migrator, "pvp", kind_first_format(kind), 0, &error) &&
		     lrg_save_migrator_add_section_step(migrator, "season", 1,
		         "season: the deserters and the duel blocks (M19 U19.2)",
		         season_section_1_to_2, NULL, NULL, &error);
	} else {
		lrg_save_migrator_set_section_version(migrator, "profile", PROFILE_SECTION_VERSION);
		lrg_save_migrator_set_section_version(migrator, "settings", SETTINGS_SECTION_VERSION);
		lrg_save_migrator_set_section_version(migrator, "social", SOCIAL_SECTION_VERSION);
		lrg_save_migrator_set_section_version(migrator, "moderation", MODERATION_SECTION_VERSION);
		lrg_save_migrator_set_section_version(migrator, "estate", ESTATE_SECTION_VERSION);
		ok = lrg_save_migrator_add_document_step(migrator, 1,
		         "account: the player section is the profile",
		         account_document_1_to_2, NULL, NULL, &error) &&
		     lrg_save_migrator_add_document_step(migrator, 2,
		         "account: the settings section",
		         account_document_2_to_3, NULL, NULL, &error) &&
		     lrg_save_migrator_add_document_step(migrator, 3,
		         "account: the social and moderation sections (U16.2)",
		         account_document_3_to_4, NULL, NULL, &error) &&
		     lrg_save_migrator_add_section_step(migrator, "profile", 1,
		         "profile: space and one position",
		         profile_section_1_to_2, NULL, NULL, &error) &&
		     lrg_save_migrator_add_section_step(migrator, "profile", 2,
		         "profile: display name, role, created, last seen",
		         profile_section_2_to_3, NULL, NULL, &error) &&
		     lrg_save_migrator_add_document_step(migrator, 6,
		         "account: the estate inbox (M18 U18.3)",
		         account_document_6_to_7, NULL, NULL, &error) &&
		     add_unchanged_steps(migrator, "account", 4, 1u << 6, &error);
	}
	/* the table above is constant: a failure is a programming error */
	if (!ok)
		g_error("server store: bad migration table: %s", error->message);
	return g_steal_pointer(&migrator);
}

/* one migrator per kind, built once and never changed (thread-safe use);
 * a mod's record never reaches here (lf_server_store_convert() refuses
 * it), an unknown kind takes the account's */
static LrgSaveMigrator *
get_migrator(LfServerRecordKind kind)
{
	static gsize once[RECORD_KINDS];
	static LrgSaveMigrator *migrators[RECORD_KINDS];

	if ((guint)kind >= RECORD_KINDS)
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
	/* M16 (U16.5): a mod's sections are versioned by the mod itself */
	if (kind == LF_SERVER_RECORD_MOD) {
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED,
		            "server mod records convert with the mod's own steps (LfServerMods)");
		return NULL;
	}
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
	/* M18: a kind is never older than the format it began with */
	if (lrg_save_document_get_format_version(document) < kind_first_format(kind)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INCOMPATIBLE,
		            "server %s record: format %u is older than the kind (format %u)",
		            lf_enum_to_nick(LF_TYPE_SERVER_RECORD_KIND, (gint)kind),
		            lrg_save_document_get_format_version(document), kind_first_format(kind));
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
	return lrg_save_document_to_variant(document);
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
	g_clear_pointer(&self->reports, g_variant_unref);
	g_clear_pointer(&self->accounts, g_hash_table_unref);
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
	self->accounts = g_hash_table_new_full(g_str_hash, g_str_equal, g_free,
	                                       (GDestroyNotify)g_hash_table_unref);
	self->realm_extra = g_hash_table_new_full(g_str_hash, g_str_equal, g_free,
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
	g_autoptr(GVariant) batch = NULL;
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
	/* the batch is borrowed by the store: sink the builder's floating one */
	batch = g_variant_ref_sink(g_variant_builder_end(&changes));
	if (!lrg_mmo_store_commit(self->store, batch, &local)) {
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
		g_clear_pointer(&self->reports, g_variant_unref);
		self->reports = g_variant_ref_sink(default_reports());
		/* M18: the services' sections of a new realm */
		g_hash_table_remove_all(self->realm_extra);
		g_hash_table_replace(self->realm_extra, g_strdup("market"),
		                     g_variant_ref_sink(new_market_section()));
		g_hash_table_replace(self->realm_extra, g_strdup("crafting"),
		                     g_variant_ref_sink(new_crafting_section()));
		g_hash_table_replace(self->realm_extra, g_strdup("estate"),
		                     g_variant_ref_sink(new_realm_estate_section()));
		if (!lf_server_store_save_realm(self, realm_state, stats_state, error))
			return NULL;
		return g_variant_ref(realm_state);
	}
	g_clear_pointer(&self->stats, g_variant_unref);
	self->stats = lrg_save_document_get_section(document, "stats");
	if (self->stats != NULL)
		g_variant_ref(self->stats);
	g_clear_pointer(&self->reports, g_variant_unref);
	self->reports = lrg_save_document_get_section(document, "reports");
	if (self->reports != NULL)
		g_variant_ref(self->reports);
	else
		self->reports = g_variant_ref_sink(default_reports());
	{
		g_auto(GStrv) names = NULL;
		guint i;

		/* M18: every other section (the services', e.g. "market") rides
		 * along with each realm write */
		g_hash_table_remove_all(self->realm_extra);
		names = lrg_save_document_get_section_names(document);
		for (i = 0; names != NULL && names[i] != NULL; i++) {
			if (g_strcmp0(names[i], "realm") == 0 || g_strcmp0(names[i], "stats") == 0 ||
			    g_strcmp0(names[i], "reports") == 0)
				continue;
			g_hash_table_replace(self->realm_extra, g_strdup(names[i]),
			                     g_variant_ref(lrg_save_document_get_section(document, names[i])));
		}
	}
	if (!lrg_save_document_has_section(document, "realm")) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "server store: the realm record has no realm");
		return NULL;
	}
	g_object_set_data_full(G_OBJECT(self), REALM_CACHE_KEY,
	                       g_variant_ref(lrg_save_document_get_section(document, "realm")),
	                       (GDestroyNotify)g_variant_unref);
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

/* the realm's sections as cached, @realm replacing the realm section */
static gboolean
write_realm(
	LfServerStore  *self,
	GVariant       *realm,
	GVariant       *stats,
	GVariant       *reports,
	GError        **error
){
	g_autoptr(LrgSaveDocument) document = NULL;
	g_autoptr(GVariant) out = NULL;

	document = lrg_save_document_new(LF_SERVER_STATE_FORMAT);
	lrg_save_document_set_section(document, "realm", realm, REALM_SECTION_VERSION);
	lrg_save_document_set_section(document, "stats", stats, STATS_SECTION_VERSION);
	lrg_save_document_set_section(document, "reports", reports, REPORTS_SECTION_VERSION);
	{
		GHashTableIter iter;
		gpointer key;
		gpointer value;

		/* M18: the services' sections, each at its current version */
		g_hash_table_iter_init(&iter, self->realm_extra);
		while (g_hash_table_iter_next(&iter, &key, &value))
			lrg_save_document_set_section(document, (const gchar *)key, (GVariant *)value,
			                              lrg_save_migrator_get_section_version(
			                                  get_migrator(LF_SERVER_RECORD_REALM),
			                                  (const gchar *)key));
	}
	out = lrg_save_document_to_variant(document);
	return write_document(self, REALM_KEY, out, NULL, 0, error);
}

gboolean
lf_server_store_save_realm(
	LfServerStore  *self,
	GVariant       *realm,
	GVariant       *stats,
	GError        **error
){
	g_autoptr(GVariant) realm_owned = NULL;
	g_autoptr(GVariant) stats_owned = NULL;
	g_autoptr(GVariant) reports = NULL;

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
	reports = self->reports != NULL ? g_variant_ref(self->reports)
	                                : g_variant_ref_sink(default_reports());

	if (!write_realm(self, realm_owned, stats_owned, reports, error))
		return FALSE;
	g_clear_pointer(&self->stats, g_variant_unref);
	self->stats = g_variant_ref(stats_owned);
	g_object_set_data_full(G_OBJECT(self), REALM_CACHE_KEY, g_variant_ref(realm_owned),
	                       (GDestroyNotify)g_variant_unref);
	return TRUE;
}

/* ------------------------------------------------------------------ */
/* Accounts                                                           */

/* the cached sections of @account's record, NULL when not cached */
static GHashTable *
cached_account(
	LfServerStore *self,
	const gchar   *account
){
	return (GHashTable *)g_hash_table_lookup(self->accounts, account);
}

/* caches every section of @document for @account */
static GHashTable *
cache_account(
	LfServerStore   *self,
	const gchar     *account,
	LrgSaveDocument *document
){
	GHashTable *sections;
	guint i;

	sections = g_hash_table_new_full(g_str_hash, g_str_equal, g_free,
	                                 (GDestroyNotify)g_variant_unref);
	if (lrg_save_document_has_section(document, "profile"))
		g_hash_table_insert(sections, g_strdup("profile"),
		                    g_variant_ref(lrg_save_document_get_section(document, "profile")));
	for (i = 0; account_extras[i] != NULL; i++) {
		if (lrg_save_document_has_section(document, account_extras[i]))
			g_hash_table_insert(sections, g_strdup(account_extras[i]),
			                    g_variant_ref(lrg_save_document_get_section(document,
			                                                                account_extras[i])));
	}
	g_hash_table_replace(self->accounts, g_strdup(account), sections);
	return sections;
}

/* reads @account's record into the cache; NOT_FOUND without one */
static GHashTable *
load_account_sections(
	LfServerStore  *self,
	const gchar    *account,
	GError        **error
){
	g_autoptr(LrgSaveDocument) document = NULL;
	g_autofree gchar *key = NULL;
	GHashTable *sections;

	if (!lf_online_account_is_valid(account)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "server store: bad account id");
		return NULL;
	}
	sections = cached_account(self, account);
	if (sections != NULL)
		return sections;
	key = g_strconcat(ACCOUNT_KEY_PREFIX, account, NULL);
	document = read_document(self, LF_SERVER_RECORD_ACCOUNT, key, error);
	if (document == NULL)
		return NULL;
	if (!lrg_save_document_has_section(document, "profile")) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "server store %s: no profile", key);
		return NULL;
	}
	return cache_account(self, account, document);
}

/* writes @account's cached sections, defaults for the missing ones */
static gboolean
write_account(
	LfServerStore  *self,
	const gchar    *account,
	GHashTable     *sections,
	GError        **error
){
	g_autoptr(LrgSaveDocument) document = NULL;
	g_autoptr(GVariant) out = NULL;
	g_autofree gchar *key = NULL;
	guint i;

	document = lrg_save_document_new(LF_SERVER_STATE_FORMAT);
	lrg_save_document_set_section(document, "profile",
	                              (GVariant *)g_hash_table_lookup(sections, "profile"),
	                              PROFILE_SECTION_VERSION);
	for (i = 0; account_extras[i] != NULL; i++) {
		GVariant *value;

		value = (GVariant *)g_hash_table_lookup(sections, account_extras[i]);
		if (value == NULL) {
			value = g_variant_ref_sink(default_account_section(account_extras[i]));
			g_hash_table_insert(sections, g_strdup(account_extras[i]), value);
		}
		lrg_save_document_set_section(document, account_extras[i], value,
		                              account_section_version(account_extras[i]));
	}
	key = g_strconcat(ACCOUNT_KEY_PREFIX, account, NULL);
	out = lrg_save_document_to_variant(document);
	return write_document(self, key, out, NULL, 0, error);
}

GVariant *
lf_server_store_load_account(
	LfServerStore  *self,
	const gchar    *account,
	GError        **error
){
	g_autoptr(LrgSaveDocument) document = NULL;
	g_autofree gchar *key = NULL;
	GHashTable *sections;

	g_return_val_if_fail(LF_IS_SERVER_STORE(self), NULL);

	if (!lf_online_account_is_valid(account)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "server store: bad account id");
		return NULL;
	}
	/* a log-in reads the stored record afresh (an administrator may have
	 * changed it with the server stopped) */
	key = g_strconcat(ACCOUNT_KEY_PREFIX, account, NULL);
	document = read_document(self, LF_SERVER_RECORD_ACCOUNT, key, error);
	if (document == NULL)
		return NULL;
	if (!lrg_save_document_has_section(document, "profile")) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "server store %s: no profile", key);
		return NULL;
	}
	sections = cache_account(self, account, document);
	return g_variant_ref((GVariant *)g_hash_table_lookup(sections, "profile"));
}

gboolean
lf_server_store_save_account(
	LfServerStore  *self,
	const gchar    *account,
	GVariant       *profile,
	GError        **error
){
	g_autoptr(GVariant) owned = NULL;
	GHashTable *sections;

	g_return_val_if_fail(LF_IS_SERVER_STORE(self), FALSE);
	g_return_val_if_fail(profile != NULL, FALSE);

	owned = g_variant_ref_sink(profile);
	if (!lf_online_account_is_valid(account) ||
	    !g_variant_is_of_type(owned, G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "server store: bad account id or profile");
		return FALSE;
	}
	sections = cached_account(self, account);
	if (sections == NULL) {
		g_autoptr(GError) local = NULL;

		/* keep what a record written elsewhere holds; a new one starts
		 * from the defaults */
		sections = load_account_sections(self, account, &local);
		if (sections == NULL && !g_error_matches(local, LF_ERROR, LF_ERROR_NOT_FOUND)) {
			g_propagate_error(error, g_steal_pointer(&local));
			return FALSE;
		}
		if (sections == NULL) {
			sections = g_hash_table_new_full(g_str_hash, g_str_equal, g_free,
			                                 (GDestroyNotify)g_variant_unref);
			g_hash_table_replace(self->accounts, g_strdup(account), sections);
		}
	}
	g_hash_table_replace(sections, g_strdup("profile"), g_variant_ref(owned));
	return write_account(self, account, sections, error);
}

gboolean
lf_server_store_has_account(
	LfServerStore *self,
	const gchar   *account
){
	g_return_val_if_fail(LF_IS_SERVER_STORE(self), FALSE);
	return lf_online_account_is_valid(account) &&
	       load_account_sections(self, account, NULL) != NULL;
}

GVariant *
lf_server_store_load_account_section(
	LfServerStore  *self,
	const gchar    *account,
	const gchar    *section,
	GError        **error
){
	GHashTable *sections;
	GVariant *value;

	g_return_val_if_fail(LF_IS_SERVER_STORE(self), NULL);

	if (account_section_version(section) == 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "server store: accounts have no section %s", section != NULL ? section : "");
		return NULL;
	}
	sections = load_account_sections(self, account, error);
	if (sections == NULL)
		return NULL;
	value = (GVariant *)g_hash_table_lookup(sections, section);
	if (value == NULL) {
		value = g_variant_ref_sink(default_account_section(section));
		g_hash_table_insert(sections, g_strdup(section), value);
	}
	return g_variant_ref(value);
}

gboolean
lf_server_store_save_account_section(
	LfServerStore  *self,
	const gchar    *account,
	const gchar    *section,
	GVariant       *value,
	GError        **error
){
	g_autoptr(GVariant) owned = NULL;
	GHashTable *sections;

	g_return_val_if_fail(LF_IS_SERVER_STORE(self), FALSE);
	g_return_val_if_fail(value != NULL, FALSE);

	owned = g_variant_ref_sink(value);
	if (account_section_version(section) == 0 || g_strcmp0(section, "profile") == 0 ||
	    !g_variant_is_of_type(owned, G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "server store: %s is not a writable account section of a{sv}",
		            section != NULL ? section : "");
		return FALSE;
	}
	sections = load_account_sections(self, account, error);
	if (sections == NULL)
		return FALSE;
	g_hash_table_replace(sections, g_strdup(section), g_variant_ref(owned));
	return write_account(self, account, sections, error);
}

/* ------------------------------------------------------------------ */
/* Reports                                                            */

static gchar *
report_key(guint64 number)
{
	return g_strdup_printf(REPORT_KEY_PREFIX "%" G_GUINT64_FORMAT, number);
}

/* the realm record with @reports, the cached realm and stats kept */
static gboolean
write_reports(
	LfServerStore  *self,
	GVariant       *reports,
	GError        **error
){
	GVariant *realm;
	g_autoptr(GVariant) owned = NULL;
	g_autoptr(GVariant) stats = NULL;

	owned = g_variant_ref_sink(reports);
	realm = (GVariant *)g_object_get_data(G_OBJECT(self), REALM_CACHE_KEY);
	if (realm == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "server store: the realm is not loaded");
		return FALSE;
	}
	stats = self->stats != NULL ? g_variant_ref(self->stats)
	                            : g_variant_ref_sink(g_variant_new_array(G_VARIANT_TYPE("{sv}"),
	                                                                     NULL, 0));
	if (!write_realm(self, realm, stats, owned, error))
		return FALSE;
	g_clear_pointer(&self->reports, g_variant_unref);
	self->reports = g_variant_ref(owned);
	return TRUE;
}

/* the open list of the reports section */
static GArray *
open_reports(LfServerStore *self)
{
	g_autoptr(GVariant) list = NULL;
	GArray *numbers;
	GVariantIter iter;
	guint64 number;

	numbers = g_array_new(FALSE, FALSE, sizeof(guint64));
	if (self->reports == NULL)
		return numbers;
	list = g_variant_lookup_value(self->reports, "open", G_VARIANT_TYPE("at"));
	if (list == NULL)
		return numbers;
	g_variant_iter_init(&iter, list);
	while (g_variant_iter_next(&iter, "t", &number))
		g_array_append_val(numbers, number);
	return numbers;
}

static GVariant *
reports_section(
	guint64  next,
	GArray  *open
){
	GVariantDict dict;

	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "next", "t", next);
	g_variant_dict_insert_value(&dict, "open",
	                            g_variant_new_fixed_array(G_VARIANT_TYPE_UINT64, open->data,
	                                                      open->len, sizeof(guint64)));
	return g_variant_dict_end(&dict);
}

guint64
lf_server_store_add_report(
	LfServerStore  *self,
	GVariant       *report,
	GError        **error
){
	g_autoptr(GVariant) owned = NULL;
	g_autoptr(GVariant) section = NULL;
	g_autoptr(GVariant) out = NULL;
	g_autoptr(LrgSaveDocument) document = NULL;
	g_autoptr(GArray) open = NULL;
	g_autofree gchar *key = NULL;
	GVariantDict dict;
	guint64 number;

	g_return_val_if_fail(LF_IS_SERVER_STORE(self), 0);
	g_return_val_if_fail(report != NULL, 0);

	owned = g_variant_ref_sink(report);
	if (!g_variant_is_of_type(owned, G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "server store: a report is a{sv}");
		return 0;
	}
	if (self->reports == NULL ||
	    !g_variant_lookup(self->reports, "next", "t", &number) || number == 0)
		number = 1;

	g_variant_dict_init(&dict, owned);
	g_variant_dict_insert(&dict, "created", "x", g_get_real_time() / G_USEC_PER_SEC);
	g_variant_dict_insert(&dict, "status", "s", "open");
	g_variant_dict_insert(&dict, "closed-by", "s", "");
	section = g_variant_ref_sink(g_variant_dict_end(&dict));
	document = lrg_save_document_new(LF_SERVER_STATE_FORMAT);
	lrg_save_document_set_section(document, "report", section, REPORT_SECTION_VERSION);
	out = lrg_save_document_to_variant(document);
	key = report_key(number);
	if (!write_document(self, key, out, NULL, 0, error))
		return 0;

	open = open_reports(self);
	g_array_append_val(open, number);
	if (!write_reports(self, reports_section(number + 1, open), error))
		return 0;
	return number;
}

GVariant *
lf_server_store_load_report(
	LfServerStore  *self,
	guint64         number,
	GError        **error
){
	g_autoptr(LrgSaveDocument) document = NULL;
	g_autofree gchar *key = NULL;

	g_return_val_if_fail(LF_IS_SERVER_STORE(self), NULL);

	key = report_key(number);
	document = read_document(self, LF_SERVER_RECORD_REPORT, key, error);
	if (document == NULL)
		return NULL;
	if (!lrg_save_document_has_section(document, "report")) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "server store %s: no report", key);
		return NULL;
	}
	return g_variant_ref(lrg_save_document_get_section(document, "report"));
}

gboolean
lf_server_store_close_report(
	LfServerStore  *self,
	guint64         number,
	const gchar    *closed_by,
	GError        **error
){
	g_autoptr(GVariant) report = NULL;
	g_autoptr(GVariant) section = NULL;
	g_autoptr(GVariant) out = NULL;
	g_autoptr(LrgSaveDocument) document = NULL;
	g_autoptr(GArray) open = NULL;
	g_autofree gchar *key = NULL;
	GVariantDict dict;
	guint64 next;
	guint i;
	gboolean found;

	g_return_val_if_fail(LF_IS_SERVER_STORE(self), FALSE);

	open = open_reports(self);
	found = FALSE;
	for (i = 0; i < open->len; i++) {
		if (g_array_index(open, guint64, i) == number) {
			g_array_remove_index(open, i);
			found = TRUE;
			break;
		}
	}
	if (!found) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no open report #%" G_GUINT64_FORMAT,
		            number);
		return FALSE;
	}
	report = lf_server_store_load_report(self, number, error);
	if (report == NULL)
		return FALSE;
	g_variant_dict_init(&dict, report);
	g_variant_dict_insert(&dict, "status", "s", "closed");
	g_variant_dict_insert(&dict, "closed-by", "s", closed_by != NULL ? closed_by : "");
	section = g_variant_ref_sink(g_variant_dict_end(&dict));
	document = lrg_save_document_new(LF_SERVER_STATE_FORMAT);
	lrg_save_document_set_section(document, "report", section, REPORT_SECTION_VERSION);
	out = lrg_save_document_to_variant(document);
	key = report_key(number);
	if (!write_document(self, key, out, NULL, 0, error))
		return FALSE;
	if (self->reports == NULL || !g_variant_lookup(self->reports, "next", "t", &next))
		next = number + 1;
	return write_reports(self, reports_section(next, open), error);
}

GArray *
lf_server_store_list_open_reports(LfServerStore *self)
{
	g_return_val_if_fail(LF_IS_SERVER_STORE(self), NULL);
	return open_reports(self);
}

GVariant *
lf_server_store_load_groups(
	LfServerStore  *self,
	GError        **error
){
	g_autoptr(LrgSaveDocument) document = NULL;

	g_return_val_if_fail(LF_IS_SERVER_STORE(self), NULL);

	document = read_document(self, LF_SERVER_RECORD_GROUPS, GROUPS_KEY, error);
	if (document == NULL)
		return NULL;
	if (!lrg_save_document_has_section(document, "groups") ||
	    !g_variant_is_of_type(lrg_save_document_get_section(document, "groups"),
	                          G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "server store %s: no groups", GROUPS_KEY);
		return NULL;
	}
	return g_variant_ref(lrg_save_document_get_section(document, "groups"));
}

gboolean
lf_server_store_save_groups(
	LfServerStore  *self,
	GVariant       *groups,
	GError        **error
){
	g_autoptr(LrgSaveDocument) document = NULL;
	g_autoptr(GVariant) owned = NULL;
	g_autoptr(GVariant) out = NULL;

	g_return_val_if_fail(LF_IS_SERVER_STORE(self), FALSE);
	g_return_val_if_fail(groups != NULL, FALSE);

	owned = g_variant_ref_sink(groups);
	if (!g_variant_is_of_type(owned, G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "server store: groups are a{sv}");
		return FALSE;
	}
	document = lrg_save_document_new(LF_SERVER_STATE_FORMAT);
	lrg_save_document_set_section(document, "groups", owned, GROUPS_SECTION_VERSION);
	out = lrg_save_document_to_variant(document);
	return write_document(self, GROUPS_KEY, out, NULL, 0, error);
}

/* ------------------------------------------------------------------ */
/* M16 (U16.5): server mods' records                                  */

GVariant *
lf_server_store_read_mod(
	LfServerStore  *self,
	const gchar    *mod_id,
	GError        **error
){
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(GVariant) stored = NULL;
	g_autoptr(GError) local = NULL;
	g_autofree gchar *key = NULL;
	guint64 revision;

	g_return_val_if_fail(LF_IS_SERVER_STORE(self), NULL);

	if (!lf_online_mod_id_is_valid(mod_id)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "server store: bad mod id");
		return NULL;
	}
	key = g_strconcat(MOD_KEY_PREFIX, mod_id, NULL);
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
	return g_steal_pointer(&stored);
}

gboolean
lf_server_store_write_mod(
	LfServerStore  *self,
	const gchar    *mod_id,
	GVariant       *document,
	GVariant       *backup,
	guint           backup_version,
	GError        **error
){
	g_autoptr(GVariant) owned = NULL;
	g_autoptr(GVariant) backup_owned = NULL;
	g_autoptr(GVariant) backup_normal = NULL;
	g_autoptr(GBytes) backup_bytes = NULL;
	g_autoptr(GBytes) existing = NULL;
	g_autoptr(GError) missing = NULL;
	g_autoptr(GVariant) normal = NULL;
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(GError) local = NULL;
	g_autofree gchar *key = NULL;
	g_autofree gchar *backup_key = NULL;
	g_autoptr(GVariant) batch = NULL;
	GVariantBuilder changes;
	guint64 revision;
	guint64 backup_revision;

	g_return_val_if_fail(LF_IS_SERVER_STORE(self), FALSE);
	g_return_val_if_fail(document != NULL, FALSE);

	owned = g_variant_ref_sink(document);
	backup_owned = backup != NULL ? g_variant_ref_sink(backup) : NULL;
	if (!lf_online_mod_id_is_valid(mod_id) ||
	    !g_variant_is_of_type(owned, G_VARIANT_TYPE(LRG_SAVE_DOCUMENT_VARIANT_TYPE))) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "server store: bad mod id or mod record");
		return FALSE;
	}
	key = g_strconcat(MOD_KEY_PREFIX, mod_id, NULL);
	normal = g_variant_get_normal_form(owned);
	bytes = g_variant_get_data_as_bytes(normal);
	revision = cached_revision(self, key);

	g_variant_builder_init(&changes, G_VARIANT_TYPE("a(stay)"));
	g_variant_builder_add(&changes, "(st@ay)", key, revision,
	                      g_variant_new_from_bytes(G_VARIANT_TYPE_BYTESTRING, bytes, TRUE));
	/* a conversion keeps the old record beside it, the first time only */
	if (backup_owned != NULL) {
		backup_key = g_strdup_printf("%s.state-v%u", key, backup_version);
		existing = lrg_mmo_store_read(self->store, backup_key, &backup_revision, &missing);
		if (existing == NULL) {
			backup_normal = g_variant_get_normal_form(backup_owned);
			backup_bytes = g_variant_get_data_as_bytes(backup_normal);
			g_variant_builder_add(&changes, "(st@ay)", backup_key, (guint64)0,
			                      g_variant_new_from_bytes(G_VARIANT_TYPE_BYTESTRING,
			                                               backup_bytes, TRUE));
		}
	}
	/* the batch is borrowed by the store: sink the builder's floating one */
	batch = g_variant_ref_sink(g_variant_builder_end(&changes));
	if (!lrg_mmo_store_commit(self->store, batch, &local)) {
		g_set_error(error, LF_ERROR, LF_ERROR_IO, "server store %s: %s", key, local->message);
		return FALSE;
	}
	cache_revision(self, key, revision + 1);
	return TRUE;
}

GBytes *
lf_server_store_read_key(
	LfServerStore  *self,
	const gchar    *key,
	GError        **error
){
	g_autoptr(GError) local = NULL;
	GBytes *bytes;
	guint64 revision;

	g_return_val_if_fail(LF_IS_SERVER_STORE(self), NULL);
	g_return_val_if_fail(key != NULL, NULL);

	bytes = lrg_mmo_store_read(self->store, key, &revision, &local);
	if (bytes == NULL) {
		if (g_error_matches(local, G_IO_ERROR, G_IO_ERROR_NOT_FOUND))
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "server store: no record %s", key);
		else
			g_set_error(error, LF_ERROR, LF_ERROR_IO, "server store %s: %s", key, local->message);
	}
	return bytes;
}

/* ------------------------------------------------------------------ */
/* U17.1: the shared world's records                                  */

typedef struct {
	const gchar *name;
	guint        version;
} SectionInfo;

static const SectionInfo character_sections[] = {
	{ "character", CHARACTER_SECTION_VERSION },
	{ "inventory", INVENTORY_SECTION_VERSION },
	{ "progress", PROGRESS_SECTION_VERSION },
	{ "spirit", SPIRIT_SECTION_VERSION },
	{ "guilds", GUILDS_SECTION_VERSION },
	{ "vault", VAULT_SECTION_VERSION },
	{ "ship", SHIP_SECTION_VERSION },
	{ NULL, 0 }
};
static const SectionInfo mailbox_sections[] = {
	{ "mailbox", MAILBOX_SECTION_VERSION },
	{ NULL, 0 }
};
static const SectionInfo room_sections[] = {
	{ "memory", MEMORY_SECTION_VERSION },
	{ NULL, 0 }
};
static const SectionInfo pvp_sections[] = {
	{ "season", SEASON_SECTION_VERSION },
	{ NULL, 0 }
};
static const SectionInfo world_sections[] = {
	{ "clock", CLOCK_SECTION_VERSION },
	{ "receipts", RECEIPTS_SECTION_VERSION },
	{ "raids", RAIDS_SECTION_VERSION },
	{ "bigcontent", CONTENT_RUNS_SECTION_VERSION },
	{ NULL, 0 }
};
static const SectionInfo cloud_sections[] = {
	{ "cloud", CLOUD_SECTION_VERSION },
	{ NULL, 0 }
};
static const SectionInfo part_sections[] = {
	{ "part", PART_SECTION_VERSION },
	{ NULL, 0 }
};
/* M18 (U18.1) */
static const SectionInfo house_sections[] = {
	{ "house", HOUSE_SECTION_VERSION },
	{ "listings", LISTINGS_SECTION_VERSION },
	{ "history", HISTORY_SECTION_VERSION },
	{ "orders", HOUSE_ORDERS_SECTION_VERSION },
	{ NULL, 0 }
};
static const SectionInfo deliveries_sections[] = {
	{ "mailbox", DELIVERIES_SECTION_VERSION },
	{ NULL, 0 }
};
/* M18 (U18.2) */
static const SectionInfo crafter_sections[] = {
	{ "professions", PROFESSIONS_SECTION_VERSION },
	{ NULL, 0 }
};
static const SectionInfo board_sections[] = {
	{ "orders", ORDERS_SECTION_VERSION },
	{ NULL, 0 }
};
/* M18 (U18.3) */
static const SectionInfo business_sections[] = {
	{ "business", BUSINESS_SECTION_VERSION },
	{ NULL, 0 }
};
static const SectionInfo warden_sections[] = {
	{ "wagons", WAGONS_SECTION_VERSION },
	{ NULL, 0 }
};

/* "ACCOUNT/SLOT/GENERATION/N": an account, a save slot, digits, N < 64 */
static gboolean
part_name_ok(const gchar *name)
{
	g_auto(GStrv) fields = NULL;
	guint64 number;
	guint i;

	if (name == NULL)
		return FALSE;
	fields = g_strsplit(name, "/", -1);
	if (g_strv_length(fields) != 4 || !lf_online_account_is_valid(fields[0]) ||
	    !lf_save_game_is_valid_slot_name(fields[1]))
		return FALSE;
	for (i = 2; i < 4; i++)
		if (fields[i][0] == '\0' || strspn(fields[i], "0123456789") != strlen(fields[i]) ||
		    strlen(fields[i]) > 19)
			return FALSE;
	number = g_ascii_strtoull(fields[3], NULL, 10);
	return number < 64;
}

static const SectionInfo finder_sections[] = {
	{ "queue", QUEUE_SECTION_VERSION },
	{ "instances", INSTANCES_SECTION_VERSION },
	{ "completions", COMPLETIONS_SECTION_VERSION },
	{ NULL, 0 }
};

/* the store key of a shared world record, or NULL with @error */
static gchar *
world_record_key(
	LfServerRecordKind    kind,
	const gchar          *name,
	const SectionInfo   **sections,
	GError              **error
){
	switch (kind) {
	case LF_SERVER_RECORD_CHARACTER:
	case LF_SERVER_RECORD_MAILBOX:
		if (name == NULL || !lf_online_account_is_valid(name))
			break;
		*sections = kind == LF_SERVER_RECORD_CHARACTER ? character_sections : mailbox_sections;
		return g_strconcat(kind == LF_SERVER_RECORD_CHARACTER ? "librefall/character/"
		                                                      : "librefall/mail/", name, NULL);
	case LF_SERVER_RECORD_ROOM:
		if (name == NULL || !lf_online_room_key_parse(name, NULL, NULL, NULL))
			break;
		*sections = room_sections;
		return g_strconcat("librefall/room/", name, NULL);
	case LF_SERVER_RECORD_WORLD:
		*sections = world_sections;
		return g_strdup("librefall/world");
	case LF_SERVER_RECORD_CLOUD:
		if (name == NULL || !lf_online_account_is_valid(name))
			break;
		*sections = cloud_sections;
		return g_strconcat("librefall/cloud/", name, NULL);
	case LF_SERVER_RECORD_CLOUD_PART:
		if (!part_name_ok(name))
			break;
		*sections = part_sections;
		return g_strconcat("librefall/cloud-part/", name, NULL);
	/* M18 (U18.1): a house id ("realm", "region-N") or an account */
	case LF_SERVER_RECORD_HOUSE:
	case LF_SERVER_RECORD_DELIVERIES:
		if (name == NULL || !lf_online_account_is_valid(name))
			break;
		*sections = kind == LF_SERVER_RECORD_HOUSE ? house_sections : deliveries_sections;
		return g_strconcat(kind == LF_SERVER_RECORD_HOUSE ? HOUSE_KEY_PREFIX : DELIVERIES_KEY_PREFIX,
		                   name, NULL);
	/* M18 (U18.2): an account's professions, a board's name ("realm") */
	case LF_SERVER_RECORD_CRAFTER:
	case LF_SERVER_RECORD_BOARD:
		if (name == NULL || !lf_online_account_is_valid(name))
			break;
		*sections = kind == LF_SERVER_RECORD_CRAFTER ? crafter_sections : board_sections;
		return g_strconcat(kind == LF_SERVER_RECORD_CRAFTER ? CRAFTER_KEY_PREFIX : BOARD_KEY_PREFIX,
		                   name, NULL);
	/* M18 (U18.3): a business by its deed id; the realm's one warden */
	case LF_SERVER_RECORD_BUSINESS:
		if (name == NULL || !lf_online_account_is_valid(name))
			break;
		*sections = business_sections;
		return g_strconcat(BUSINESS_KEY_PREFIX, name, NULL);
	case LF_SERVER_RECORD_WARDEN:
		*sections = warden_sections;
		return g_strdup(WARDEN_KEY);
	/* M19 (U19.1): one record for the realm's finder */
	case LF_SERVER_RECORD_FINDER:
		*sections = finder_sections;
		return g_strdup(FINDER_KEY);
	/* M19 (U19.2): one record for the realm's PvP seasons */
	case LF_SERVER_RECORD_PVP:
		*sections = pvp_sections;
		return g_strdup(PVP_KEY);
	case LF_SERVER_RECORD_REALM:
	case LF_SERVER_RECORD_ACCOUNT:
	case LF_SERVER_RECORD_GROUPS:
	default:
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "server store: %s records have their own functions",
		            lf_enum_to_nick(LF_TYPE_SERVER_RECORD_KIND, (gint)kind));
		return NULL;
	}
	g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "server store: bad %s record name",
	            lf_enum_to_nick(LF_TYPE_SERVER_RECORD_KIND, (gint)kind));
	return NULL;
}

gboolean
lf_server_store_remove_record(
	LfServerStore       *self,
	LfServerRecordKind   kind,
	const gchar         *name,
	GError             **error
){
	g_autoptr(GError) local = NULL;
	g_autofree gchar *key = NULL;
	const SectionInfo *sections;
	guint64 *revision;

	g_return_val_if_fail(LF_IS_SERVER_STORE(self), FALSE);

	sections = NULL;
	key = world_record_key(kind, name, &sections, error);
	if (key == NULL)
		return FALSE;
	revision = (guint64 *)g_hash_table_lookup(self->revisions, key);
	if (!lrg_mmo_store_remove(self->store, key, revision != NULL ? *revision : 0, &local)) {
		if (g_error_matches(local, G_IO_ERROR, G_IO_ERROR_NOT_FOUND)) {
			g_hash_table_remove(self->revisions, key);
			return TRUE;
		}
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "server store: %s: %s", key, local->message);
		return FALSE;
	}
	g_hash_table_remove(self->revisions, key);
	return TRUE;
}

GVariant *
lf_server_store_load_record(
	LfServerStore       *self,
	LfServerRecordKind   kind,
	const gchar         *name,
	GError             **error
){
	g_autoptr(LrgSaveDocument) document = NULL;
	g_autofree gchar *key = NULL;
	const SectionInfo *sections;
	GVariantDict dict;
	guint i;

	g_return_val_if_fail(LF_IS_SERVER_STORE(self), NULL);

	sections = NULL;
	key = world_record_key(kind, name, &sections, error);
	if (key == NULL)
		return NULL;
	document = read_document(self, kind, key, error);
	if (document == NULL)
		return NULL;
	g_variant_dict_init(&dict, NULL);
	for (i = 0; sections[i].name != NULL; i++) {
		GVariant *section;

		section = lrg_save_document_get_section(document, sections[i].name);
		if (section != NULL)
			g_variant_dict_insert_value(&dict, sections[i].name, section);
	}
	return g_variant_ref_sink(g_variant_dict_end(&dict));
}

/* the document of a U17.1 record from its sections, and its key */
static GVariant *
record_document(
	LfServerRecordKind   kind,
	const gchar         *name,
	GVariant            *sections,
	gchar              **out_key,
	GError             **error
){
	g_autoptr(LrgSaveDocument) document = NULL;
	g_autoptr(GVariant) owned = NULL;
	g_autofree gchar *key = NULL;
	const SectionInfo *known;
	GVariantIter iter;
	const gchar *section_name;
	GVariant *value;

	owned = g_variant_ref_sink(sections);
	known = NULL;
	key = world_record_key(kind, name, &known, error);
	if (key == NULL)
		return NULL;
	if (!g_variant_is_of_type(owned, G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "server store: sections are an a{sv}");
		return NULL;
	}
	document = lrg_save_document_new(LF_SERVER_STATE_FORMAT);
	g_variant_iter_init(&iter, owned);
	while (g_variant_iter_next(&iter, "{&sv}", &section_name, &value)) {
		guint i;
		gboolean found;

		found = FALSE;
		for (i = 0; known[i].name != NULL; i++) {
			if (g_strcmp0(known[i].name, section_name) == 0) {
				lrg_save_document_set_section(document, section_name, value, known[i].version);
				found = TRUE;
				break;
			}
		}
		g_variant_unref(value);
		if (!found) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "server store: %s records have no section %s",
			            lf_enum_to_nick(LF_TYPE_SERVER_RECORD_KIND, (gint)kind), section_name);
			return NULL;
		}
	}
	*out_key = g_steal_pointer(&key);
	/* a full reference already (not floating) */
	return lrg_save_document_to_variant(document);
}

static guint64
current_revision(
	LfServerStore *self,
	const gchar   *key
);

gboolean
lf_server_store_save_record(
	LfServerStore       *self,
	LfServerRecordKind   kind,
	const gchar         *name,
	GVariant            *sections,
	GError             **error
){
	g_autoptr(GVariant) out = NULL;
	g_autofree gchar *key = NULL;

	g_return_val_if_fail(LF_IS_SERVER_STORE(self), FALSE);
	g_return_val_if_fail(sections != NULL, FALSE);

	out = record_document(kind, name, sections, &key, error);
	if (out == NULL)
		return FALSE;
	/* a record written before but not read by this store: its revision */
	if (!g_hash_table_contains(self->revisions, key))
		cache_revision(self, key, current_revision(self, key));
	return write_document(self, key, out, NULL, 0, error);
}

/* the stored revision of @key: the cache, else the store (0: none) */
static guint64
current_revision(
	LfServerStore *self,
	const gchar   *key
){
	g_autoptr(GBytes) bytes = NULL;
	guint64 revision;

	if (g_hash_table_contains(self->revisions, key))
		return cached_revision(self, key);
	revision = 0;
	bytes = lrg_mmo_store_read(self->store, key, &revision, NULL);
	if (bytes == NULL)
		revision = 0;
	return revision;
}

gboolean
lf_server_store_save_records(
	LfServerStore             *self,
	guint                      n,
	const LfServerRecordKind  *kinds,
	const gchar * const       *names,
	GVariant * const          *sections,
	GError                   **error
){
	g_autoptr(GPtrArray) keys = NULL;
	g_autoptr(GPtrArray) revisions = NULL;
	g_autoptr(GVariant) batch = NULL;
	g_autoptr(GError) local = NULL;
	GVariantBuilder changes;
	guint i;

	g_return_val_if_fail(LF_IS_SERVER_STORE(self), FALSE);
	g_return_val_if_fail(n == 0 || (kinds != NULL && names != NULL && sections != NULL), FALSE);

	if (n == 0 || n > 256) {
		/* the floating sections are still ours to drop */
		for (i = 0; i < n; i++)
			g_variant_unref(g_variant_ref_sink(sections[i]));
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "server store: 1 .. 256 records");
		return FALSE;
	}
	keys = g_ptr_array_new_with_free_func(g_free);
	revisions = g_ptr_array_new_with_free_func(g_free);
	g_variant_builder_init(&changes, G_VARIANT_TYPE("a(stay)"));
	for (i = 0; i < n; i++) {
		g_autoptr(GVariant) out = NULL;
		g_autoptr(GVariant) normal = NULL;
		g_autoptr(GBytes) bytes = NULL;
		gchar *key;
		guint64 revision;
		guint j;

		key = NULL;
		out = record_document(kinds[i], names[i], sections[i], &key, error);
		if (out == NULL) {
			for (j = i + 1; j < n; j++)
				g_variant_unref(g_variant_ref_sink(sections[j]));
			g_variant_builder_clear(&changes);
			return FALSE;
		}
		normal = g_variant_get_normal_form(out);
		bytes = g_variant_get_data_as_bytes(normal);
		revision = current_revision(self, key);
		g_variant_builder_add(&changes, "(st@ay)", key, revision,
		                      g_variant_new_from_bytes(G_VARIANT_TYPE_BYTESTRING, bytes, TRUE));
		g_ptr_array_add(keys, key);
		g_ptr_array_add(revisions, g_memdup2(&revision, sizeof(revision)));
	}
	/* the batch is borrowed by the store: sink the builder's floating one */
	batch = g_variant_ref_sink(g_variant_builder_end(&changes));
	if (!lrg_mmo_store_commit(self->store, batch, &local)) {
		g_set_error(error, LF_ERROR, LF_ERROR_IO, "server store %s: %s",
		            (const gchar *)g_ptr_array_index(keys, 0), local->message);
		return FALSE;
	}
	for (i = 0; i < n; i++)
		cache_revision(self, (const gchar *)g_ptr_array_index(keys, i),
		               *(guint64 *)g_ptr_array_index(revisions, i) + 1);
	return TRUE;
}

/* ------------------------------------------------------------------ */
/* M18 (U18.1): the services' realm sections and the store beneath    */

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
	g_autoptr(GVariant) previous = NULL;
	g_autoptr(GVariant) stats = NULL;
	g_autoptr(GVariant) reports = NULL;
	GVariant *realm;

	g_return_val_if_fail(LF_IS_SERVER_STORE(self), FALSE);
	g_return_val_if_fail(name != NULL && value != NULL, FALSE);

	owned = g_variant_ref_sink(value);
	/* only a section the realm's migrator knows, never the store's own */
	if (g_strcmp0(name, "realm") == 0 || g_strcmp0(name, "stats") == 0 ||
	    g_strcmp0(name, "reports") == 0 ||
	    lrg_save_migrator_get_section_version(get_migrator(LF_SERVER_RECORD_REALM), name) == 0 ||
	    !g_variant_is_of_type(owned, G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "server store: %s is not a realm section a service may write", name);
		return FALSE;
	}
	realm = (GVariant *)g_object_get_data(G_OBJECT(self), REALM_CACHE_KEY);
	if (realm == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "server store: the realm is not loaded");
		return FALSE;
	}
	stats = self->stats != NULL ? g_variant_ref(self->stats)
	                            : g_variant_ref_sink(g_variant_new_array(G_VARIANT_TYPE("{sv}"),
	                                                                     NULL, 0));
	reports = self->reports != NULL ? g_variant_ref(self->reports)
	                                : g_variant_ref_sink(default_reports());
	previous = g_hash_table_lookup(self->realm_extra, name) != NULL
	           ? g_variant_ref((GVariant *)g_hash_table_lookup(self->realm_extra, name)) : NULL;
	g_hash_table_replace(self->realm_extra, g_strdup(name), g_variant_ref(owned));
	if (!write_realm(self, realm, stats, reports, error)) {
		/* a failed write leaves the cache as it was */
		if (previous != NULL)
			g_hash_table_replace(self->realm_extra, g_strdup(name), g_steal_pointer(&previous));
		else
			g_hash_table_remove(self->realm_extra, name);
		return FALSE;
	}
	return TRUE;
}

/* ------------------------------------------------------------------ */
/* M18 (U18.3): the estate's records                                  */

/* the one section of a single-section record (a{sv}), or NULL */
static GVariant *
load_single(
	LfServerStore       *self,
	LfServerRecordKind   kind,
	const gchar         *name,
	const gchar         *section,
	GError             **error
){
	g_autoptr(GVariant) sections = NULL;
	GVariant *value;

	sections = lf_server_store_load_record(self, kind, name, error);
	if (sections == NULL)
		return NULL;
	value = g_variant_lookup_value(sections, section, G_VARIANT_TYPE_VARDICT);
	if (value == NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "server store: the %s record has no %s",
		            lf_enum_to_nick(LF_TYPE_SERVER_RECORD_KIND, (gint)kind), section);
	return value;
}

/* writes a single-section record (@value floating, a{sv}) */
static gboolean
save_single(
	LfServerStore       *self,
	LfServerRecordKind   kind,
	const gchar         *name,
	const gchar         *section,
	GVariant            *value,
	GError             **error
){
	g_autoptr(GVariant) owned = NULL;
	GVariantDict sections;

	owned = g_variant_ref_sink(value);
	if (!g_variant_is_of_type(owned, G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "server store: %s is an a{sv}", section);
		return FALSE;
	}
	g_variant_dict_init(&sections, NULL);
	g_variant_dict_insert_value(&sections, section, owned);
	return lf_server_store_save_record(self, kind, name, g_variant_dict_end(&sections), error);
}

GVariant *
lf_server_store_load_business(
	LfServerStore  *self,
	const gchar    *deed,
	GError        **error
){
	g_return_val_if_fail(LF_IS_SERVER_STORE(self), NULL);
	return load_single(self, LF_SERVER_RECORD_BUSINESS, deed, "business", error);
}

gboolean
lf_server_store_save_business(
	LfServerStore  *self,
	const gchar    *deed,
	GVariant       *business,
	GError        **error
){
	g_return_val_if_fail(LF_IS_SERVER_STORE(self), FALSE);
	g_return_val_if_fail(business != NULL, FALSE);
	return save_single(self, LF_SERVER_RECORD_BUSINESS, deed, "business", business, error);
}

GVariant *
lf_server_store_load_wagons(
	LfServerStore  *self,
	GError        **error
){
	g_return_val_if_fail(LF_IS_SERVER_STORE(self), NULL);
	return load_single(self, LF_SERVER_RECORD_WARDEN, NULL, "wagons", error);
}

gboolean
lf_server_store_save_wagons(
	LfServerStore  *self,
	GVariant       *wagons,
	GError        **error
){
	g_return_val_if_fail(LF_IS_SERVER_STORE(self), FALSE);
	g_return_val_if_fail(wagons != NULL, FALSE);
	return save_single(self, LF_SERVER_RECORD_WARDEN, NULL, "wagons", wagons, error);
}
