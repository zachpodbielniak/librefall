/*
 * lf-server-store.h - the server's persistent state, versioned and
 * converted step by step
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M16 unit U16.1.  The server keeps its state in libregnum's
 * LrgMmoStore (SQLite by default, PostgreSQL optionally), one record per
 * realm and one per account.  Every record is an LrgSaveDocument (a
 * format version, named GVariant sections and their versions), and the
 * same conversion contract as save games applies (docs/design/m8-contract.org,
 * "Save conversion"): a record written by any earlier server is read,
 * converted by LrgSaveMigrator's chained document and section steps,
 * written back in the current format with the old bytes kept beside it,
 * and never loses data.  A step that fails changes nothing.  The layouts
 * and steps are in docs/online/state.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_SERVER_STORE_H
#define LF_SERVER_STORE_H

#include <glib-object.h>

#include "lf-types.h"

G_BEGIN_DECLS

/**
 * LF_SERVER_STATE_FORMAT:
 * The format version of every record the server writes.  Raised with a
 * document step in lf-server-store.c (docs/online/state.org).
 */
#define LF_SERVER_STATE_FORMAT (10)

/**
 * LfServerRecordKind:
 * @LF_SERVER_RECORD_REALM: the realm record: section "realm" (name,
 *   created, motd, next entity id, protocol) and "stats" (logins, peak
 *   players) (nick "realm")
 * @LF_SERVER_RECORD_ACCOUNT: an account's record: section "profile"
 *   (display name, space, position, role, created, last seen),
 *   "settings", and since format 4 (U16.2) "social" (friends, ignores,
 *   channels) and "moderation" (mute) (nick "account")
 * @LF_SERVER_RECORD_REPORT: a player's report to the staff (U16.2,
 *   format 4): section "report" (nick "report")
 * @LF_SERVER_RECORD_GROUPS: the parties and raid groups (U16.3): section
 *   "groups" (next group id, the groups with their members) (nick
 *   "groups")
 * @LF_SERVER_RECORD_MOD: a server mod's state: section "state" (the mod's
 *   own text, at the version the mod declares) and "meta" (the mod's
 *   version, when it was saved) (nick "mod"; M16 U16.5)
 * @LF_SERVER_RECORD_CHARACTER: a realm character, the cloud save of an
 *   account (U17.1): sections "character" (v4: name, class, level,
 *   vitals, gold, attributes, renown, kills, deaths, skills, worn
 *   items, the receipts; M18: the materials and the crafts import; M19
 *   U19.2: the PvP tally and titles (v5); M19 U19.4: the big content's
 *   ledger (v6)), "inventory" (v1: the items), (the gaps unit)
 *   "progress" (v1) and (the gaps unit G5) "spirit" (v1: the realm's
 *   WoW style death) (nick "character")
 * @LF_SERVER_RECORD_MAILBOX: an account's mail (U17.1): section
 *   "mailbox" (v1) (nick "mailbox")
 * @LF_SERVER_RECORD_ROOM: the memory of a server-run room (U17.1):
 *   section "memory" (v3: cleared foes, doors with their locks,
 *   containers, the living foes' places and spell points (U17.5), when
 *   it lapses) (nick "room")
 * @LF_SERVER_RECORD_WORLD: the shared world (U17.1): sections "clock"
 *   (v2, with the realm's weather) and "receipts" (v1), and (M19 U19.3) "raids" (v2:
 *   boss timers, weekly lockouts, mounts won, the damage of raided towns,
 *   the rewards owed to players away) and (the M19 integration)
 *   "bigcontent" (v1: the big content's runs and open Elite Gates)
 *   (nick "world")
 * @LF_SERVER_RECORD_CLOUD: an account's cloud saves (U17.1): section
 *   "cloud" (v2: the slots, each a whole save file of the game, kept
 *   compressed in its part records and converted by the game's own save
 *   steps when it is fetched) (nick "cloud")
 * @LF_SERVER_RECORD_CLOUD_PART: one part of a cloud save (U17.1), named
 *   "ACCOUNT/SLOT/GENERATION/N": section "part" (v1: data ay, at most
 *   %LF_SERVER_CLOUD_PART bytes) (nick "cloud-part")
 * @LF_SERVER_RECORD_HOUSE: an auction house (M18 U18.1, from format 5):
 *   sections "house", "listings" and "history" (nick "house")
 * @LF_SERVER_RECORD_DELIVERIES: an account's market deliveries and trade
 *   escrow (M18 U18.1, from format 5): section "mailbox" (nick
 *   "deliveries"; U18.1's "mailbox" kind, renamed beside M17's mail)
 * @LF_SERVER_RECORD_CRAFTER: an account's realm professions (M18 U18.2,
 *   from format 6): section "professions" (nick "crafter")
 * @LF_SERVER_RECORD_BOARD: the notice board's crafting orders (M18
 *   U18.2, from format 6): section "orders" (nick "board")
 * @LF_SERVER_RECORD_BUSINESS: a player business on a deed (M18 U18.3,
 *   from format 7): section "business" (nick "business")
 * @LF_SERVER_RECORD_WARDEN: the wagon warden's wagons (M18 U18.3, from
 *   format 7): section "wagons" (nick "warden")
 * @LF_SERVER_RECORD_FINDER: the group finder (M19 U19.1, from format 8):
 *   sections "queue", "instances" and "completions" (nick "finder")
 * @LF_SERVER_RECORD_PVP: player against player (M19 U19.2, from format
 *   9): section "season" (v2: the season's number, start and end, the
 *   match counter, the ended seasons, the deserters, the duel blocks)
 *   (nick "pvp"); the arenas' ratings are #LrgMmoSeason's own records in
 *   the same store
 *
 * The kinds of stored record; each has its own chain of steps.
 */
/**
 * LF_SERVER_MEMORY_PLAN_LOCK:
 * The lock level a remembered door of a "memory" v1 record converts to:
 * the room plan's own lock (v1 remembered open or shut only).
 */
#define LF_SERVER_MEMORY_PLAN_LOCK (0xffffffffu)

/**
 * LF_SERVER_CLOUD_PART:
 * The most bytes of a cloud save one part record holds (a store record
 * holds at most a MiB).
 */
#define LF_SERVER_CLOUD_PART (960u * 1024u)

/**
 * LF_SERVER_CHARACTER_DEFAULT_SKILL:
 * Every skill of a new realm character, and of a "character" v2 record
 * converted to v3 (whose skills were never on record).
 */
#define LF_SERVER_CHARACTER_DEFAULT_SKILL (10)

typedef enum {
	LF_SERVER_RECORD_REALM,
	LF_SERVER_RECORD_ACCOUNT,
	LF_SERVER_RECORD_REPORT,
	LF_SERVER_RECORD_GROUPS,
	LF_SERVER_RECORD_MOD,
	LF_SERVER_RECORD_CHARACTER,
	LF_SERVER_RECORD_MAILBOX,
	LF_SERVER_RECORD_ROOM,
	LF_SERVER_RECORD_WORLD,
	LF_SERVER_RECORD_CLOUD,
	LF_SERVER_RECORD_CLOUD_PART,
	LF_SERVER_RECORD_HOUSE,
	LF_SERVER_RECORD_DELIVERIES,
	LF_SERVER_RECORD_CRAFTER,
	LF_SERVER_RECORD_BOARD,
	LF_SERVER_RECORD_BUSINESS,
	LF_SERVER_RECORD_WARDEN,
	LF_SERVER_RECORD_FINDER,
	LF_SERVER_RECORD_PVP
} LfServerRecordKind;

GType lf_server_record_kind_get_type(void) G_GNUC_CONST;
#define LF_TYPE_SERVER_RECORD_KIND (lf_server_record_kind_get_type())

#define LF_TYPE_SERVER_STORE (lf_server_store_get_type())
G_DECLARE_FINAL_TYPE(LfServerStore, lf_server_store, LF, SERVER_STORE, GObject)

/**
 * lf_server_store_new:
 * @location: a SQLite file (its directory is created), ":memory:", or
 *   "postgres:" followed by a libpq connection string
 * @error: return location for a #GError
 *
 * Opens the store.  The instance is confined to the calling thread.
 *
 * Returns: (transfer full) (nullable): the store, or %NULL with
 *   %LF_ERROR_IO
 */
LfServerStore *
lf_server_store_new(
	const gchar  *location,
	GError      **error
);

/**
 * lf_server_store_get_location:
 * @self: an #LfServerStore
 *
 * Returns: (transfer none): the location it was opened with
 */
const gchar *
lf_server_store_get_location(LfServerStore *self);

/**
 * lf_server_store_load_realm:
 * @self: an #LfServerStore
 * @default_name: the realm name of a new realm
 * @error: return location for a #GError
 *
 * Reads (and if needed converts) the realm record, or creates it.
 *
 * Returns: (transfer full) (nullable): the "realm" section, an a{sv}
 *   dictionary of the current layout
 */
GVariant *
lf_server_store_load_realm(
	LfServerStore  *self,
	const gchar    *default_name,
	GError        **error
);

/**
 * lf_server_store_save_realm:
 * @self: an #LfServerStore
 * @realm: (transfer floating): the "realm" section (a{sv})
 * @stats: (transfer floating) (nullable): the "stats" section (a{sv}),
 *   %NULL to keep the stored one
 * @error: return location for a #GError
 *
 * Returns: %TRUE when written
 */
gboolean
lf_server_store_save_realm(
	LfServerStore  *self,
	GVariant       *realm,
	GVariant       *stats,
	GError        **error
);

/**
 * lf_server_store_load_stats:
 * @self: an #LfServerStore
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the realm's "stats" section
 *   (a{sv}: logins t, peak-players u), after lf_server_store_load_realm()
 */
GVariant *
lf_server_store_load_stats(
	LfServerStore  *self,
	GError        **error
);

/**
 * lf_server_store_load_account:
 * @self: an #LfServerStore
 * @account: a valid account id
 * @error: return location for a #GError
 *
 * Reads (and if needed converts) an account's profile.
 *
 * Returns: (transfer full) (nullable): the "profile" section (a{sv}:
 *   display-name s, space s, position (ddd), role s, created x,
 *   last-seen x), or %NULL with %LF_ERROR_NOT_FOUND when the account has
 *   no record yet
 */
GVariant *
lf_server_store_load_account(
	LfServerStore  *self,
	const gchar    *account,
	GError        **error
);

/**
 * lf_server_store_save_account:
 * @self: an #LfServerStore
 * @account: a valid account id
 * @profile: (transfer floating): the "profile" section (a{sv})
 * @error: return location for a #GError
 *
 * Returns: %TRUE when written
 */
gboolean
lf_server_store_save_account(
	LfServerStore  *self,
	const gchar    *account,
	GVariant       *profile,
	GError        **error
);

/**
 * lf_server_store_has_account:
 * @self: an #LfServerStore
 * @account: an account id
 *
 * Whether the account has a record (it played once).  Reads the store.
 *
 * Returns: %TRUE when the record exists and reads
 */
gboolean
lf_server_store_has_account(
	LfServerStore *self,
	const gchar   *account
);

/**
 * lf_server_store_load_account_section:
 * @self: an #LfServerStore
 * @account: an account id
 * @section: "profile", "settings", "social" or "moderation"
 * @error: return location for a #GError
 *
 * One section of an account's record, from the cache of the records
 * this store read or wrote, else from the store (converted).
 *
 * Returns: (transfer full) (nullable): the section (a{sv}), or %NULL
 *   with %LF_ERROR_NOT_FOUND when the account has no record and
 *   %LF_ERROR_INVALID_DATA for an unknown section
 */
GVariant *
lf_server_store_load_account_section(
	LfServerStore  *self,
	const gchar    *account,
	const gchar    *section,
	GError        **error
);

/**
 * lf_server_store_save_account_section:
 * @self: an #LfServerStore
 * @account: an account id with a record
 * @section: "settings", "social" or "moderation" ("profile" goes through
 *   lf_server_store_save_account())
 * @value: (transfer floating): the section, a{sv}
 * @error: return location for a #GError
 *
 * Replaces one section and writes the record with the others kept.
 *
 * Returns: %TRUE when written; %LF_ERROR_NOT_FOUND without a record
 */
gboolean
lf_server_store_save_account_section(
	LfServerStore  *self,
	const gchar    *account,
	const gchar    *section,
	GVariant       *value,
	GError        **error
);

/**
 * lf_server_store_add_report:
 * @self: an #LfServerStore whose realm is loaded
 * @report: (transfer floating): the report section, a{sv}: reporter,
 *   reporter-display, target, target-display, reason, room, context
 *   (as); created and status are filled in
 * @error: return location for a #GError
 *
 * Stores a new report under the realm's next number and lists it as
 * open in the realm's "reports" section.
 *
 * Returns: the report's number (1 or more), 0 on error
 */
guint64
lf_server_store_add_report(
	LfServerStore  *self,
	GVariant       *report,
	GError        **error
);

/**
 * lf_server_store_load_report:
 * @self: an #LfServerStore
 * @number: a report number
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the report section, %NULL with
 *   %LF_ERROR_NOT_FOUND for an unknown number
 */
GVariant *
lf_server_store_load_report(
	LfServerStore  *self,
	guint64         number,
	GError        **error
);

/**
 * lf_server_store_close_report:
 * @self: an #LfServerStore whose realm is loaded
 * @number: an open report
 * @closed_by: who closed it (an account id or "console")
 * @error: return location for a #GError
 *
 * Returns: %TRUE when closed; %LF_ERROR_NOT_FOUND when not open
 */
gboolean
lf_server_store_close_report(
	LfServerStore  *self,
	guint64         number,
	const gchar    *closed_by,
	GError        **error
);

/**
 * lf_server_store_list_open_reports:
 * @self: an #LfServerStore whose realm is loaded
 *
 * Returns: (transfer full) (element-type guint64): the open reports'
 *   numbers, oldest first
 */
GArray *
lf_server_store_list_open_reports(LfServerStore *self);

/**
 * lf_server_store_get_conversions:
 * @self: an #LfServerStore
 *
 * Returns: how many records this store converted from an older format
 *   since it was opened
 */
guint
lf_server_store_get_conversions(LfServerStore *self);

/**
 * lf_server_store_load_groups:
 * @self: an #LfServerStore
 * @error: return location for a #GError
 *
 * Reads (and if needed converts) the groups record (U16.3).
 *
 * Returns: (transfer full) (nullable): the "groups" section (a{sv}:
 *   next-id t, groups aa{sv}: id t, kind s, leader s, rule s, master s,
 *   threshold s, cursor u, members a(ssu) of account, display name and
 *   subgroup), or %NULL with %LF_ERROR_NOT_FOUND when there is none yet
 */
GVariant *
lf_server_store_load_groups(
	LfServerStore  *self,
	GError        **error
);

/**
 * lf_server_store_save_groups:
 * @self: an #LfServerStore
 * @groups: (transfer floating): the "groups" section (a{sv})
 * @error: return location for a #GError
 *
 * Returns: %TRUE when written
 */
gboolean
lf_server_store_save_groups(
	LfServerStore  *self,
	GVariant       *groups,
	GError        **error
);

/**
 * lf_server_store_load_record:
 * @self: an #LfServerStore
 * @kind: a record kind of U17.1 (character, mailbox, room or world)
 * @name: the record's name: the account (character, mailbox), the room
 *   key (room); ignored for the world
 * @error: return location for a #GError
 * Reads (and if needed converts) a record of the shared world.
 * Returns: (transfer full) (nullable): its sections by name (a{sv}), or
 *   %NULL with %LF_ERROR_NOT_FOUND when there is none yet
 */
GVariant *
lf_server_store_load_record(
	LfServerStore       *self,
	LfServerRecordKind   kind,
	const gchar         *name,
	GError             **error
);

/**
 * lf_server_store_remove_record:
 * @self: an #LfServerStore
 * @kind: a shared world record kind (U17.1's and later)
 * @name: (nullable): the record's name (the room key of a room record)
 * @error: return location for a #GError
 *
 * M19 integration: deletes the record (lrg_mmo_store_remove(), at the
 * revision this store read or wrote, or whatever it has when it was
 * never read): a closed group finder instance leaves no room memory.
 *
 * Returns: %TRUE when removed or when there was none
 */
gboolean
lf_server_store_remove_record(
	LfServerStore       *self,
	LfServerRecordKind   kind,
	const gchar         *name,
	GError             **error
);

/**
 * lf_server_store_save_records:
 * @self: an #LfServerStore
 * @n: how many records
 * @kinds: (array length=n): their kinds (U17.1's)
 * @names: (array length=n): their names
 * @sections: (array length=n): their sections (a{sv}, transfer floating)
 * @error: return location for a #GError
 * Writes all @n records in one transaction (at most 256): all or none.
 * Returns: %TRUE when written
 */
gboolean
lf_server_store_save_records(
	LfServerStore             *self,
	guint                      n,
	const LfServerRecordKind  *kinds,
	const gchar * const       *names,
	GVariant * const          *sections,
	GError                   **error
);

/**
 * lf_server_store_save_record:
 * @self: an #LfServerStore
 * @kind: a record kind of U17.1
 * @name: the record's name (as lf_server_store_load_record())
 * @sections: (transfer floating): the sections by name (a{sv}); each
 *   must be a section of @kind and is written at its current version
 * @error: return location for a #GError
 * Returns: %TRUE when written
 */
gboolean
lf_server_store_save_record(
	LfServerStore       *self,
	LfServerRecordKind   kind,
	const gchar         *name,
	GVariant            *sections,
	GError             **error
);

/**
 * lf_server_store_convert:
 * @kind: the record's kind
 * @stored: a stored record: an LrgSaveDocument variant
 *   ("(ua{sv}a{su})") of any earlier format
 * @steps: (out) (optional): how many steps were applied
 * @error: return location for a #GError
 *
 * Converts a record to the current format and section versions without
 * a store (the store's read path and the fixture tests use it).  A
 * newer format or section version is %LF_ERROR_INCOMPATIBLE, a gap or
 * a failing step %LF_ERROR_INVALID_DATA; nothing is changed then.
 *
 * Returns: (transfer full) (nullable): the converted record, in the
 *   same variant form
 */
GVariant *
lf_server_store_convert(
	LfServerRecordKind   kind,
	GVariant            *stored,
	guint               *steps,
	GError             **error
);

/* --- M16 (U16.5): server mods' state --- */

/**
 * lf_server_store_read_mod:
 * @self: an #LfServerStore
 * @mod_id: a valid mod id (lf_online_mod_id_is_valid())
 * @error: return location for a #GError
 *
 * Reads a server mod's record ("librefall/mod/<id>") as stored, without
 * converting it: the mod's section versions are the mod's own, so its
 * steps run in #LfServerMods (docs/online/state.org, "Mod records").
 *
 * Returns: (transfer full) (nullable): the stored LrgSaveDocument
 *   variant ("(ua{sv}a{su})"), or %NULL with %LF_ERROR_NOT_FOUND when
 *   the mod has no record, %LF_ERROR_INVALID_DATA when it is damaged
 */
GVariant *
lf_server_store_read_mod(
	LfServerStore  *self,
	const gchar    *mod_id,
	GError        **error
);

/**
 * lf_server_store_write_mod:
 * @self: an #LfServerStore
 * @mod_id: a valid mod id
 * @document: (transfer floating): the record, an LrgSaveDocument variant
 * @backup: (transfer floating) (nullable): the record's previous bytes,
 *   kept under "<key>.state-v<N>" the first time (a conversion)
 * @backup_version: N, the state version of @backup
 * @error: return location for a #GError
 *
 * Returns: %TRUE when written
 */
gboolean
lf_server_store_write_mod(
	LfServerStore  *self,
	const gchar    *mod_id,
	GVariant       *document,
	GVariant       *backup,
	guint           backup_version,
	GError        **error
);

/**
 * lf_server_store_read_key:
 * @self: an #LfServerStore
 * @key: a store key
 * @error: return location for a #GError
 *
 * Reads any record's raw bytes (administration and the tests, e.g. a
 * conversion's backup).
 *
 * Returns: (transfer full) (nullable): the bytes, %NULL with
 *   %LF_ERROR_NOT_FOUND when the key is missing
 */
GBytes *
lf_server_store_read_key(
	LfServerStore  *self,
	const gchar    *key,
	GError        **error
);

/* --- M18 (U18.1): the services' realm sections, the store beneath --- */

/**
 * lf_server_store_get_backend:
 * @self: an #LfServerStore
 *
 * The transactional store underneath, shared with the services that keep
 * their own records in it (the market's balances, unique items and lots
 * on libregnum's LrgMmoMarket).
 *
 * Returns: (transfer none): the LrgMmoStore
 */
gpointer
lf_server_store_get_backend(LfServerStore *self);

/**
 * lf_server_store_load_realm_section:
 * @self: an #LfServerStore
 * @name: a service's realm section (M18: "market")
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the section (a{sv}) after
 *   lf_server_store_load_realm(), or %NULL with %LF_ERROR_NOT_FOUND
 */
GVariant *
lf_server_store_load_realm_section(
	LfServerStore  *self,
	const gchar    *name,
	GError        **error
);

/**
 * lf_server_store_save_realm_section:
 * @self: an #LfServerStore
 * @name: a service's realm section (not "realm", "stats" or "reports")
 * @value: (transfer floating): its new state (a{sv})
 * @error: return location for a #GError
 *
 * Writes the realm record with the section replaced (every other section
 * kept); the realm must be loaded.
 *
 * Returns: %TRUE when written
 */
gboolean
lf_server_store_save_realm_section(
	LfServerStore  *self,
	const gchar    *name,
	GVariant       *value,
	GError        **error
);

/* --- M18 (U18.3): the estate's records --- */

/**
 * lf_server_store_load_business:
 * @self: an #LfServerStore
 * @deed: the deed id the business runs on
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the "business" section (a{sv}),
 *   or %NULL with %LF_ERROR_NOT_FOUND
 */
GVariant *
lf_server_store_load_business(
	LfServerStore  *self,
	const gchar    *deed,
	GError        **error
);

/**
 * lf_server_store_save_business:
 * @self: an #LfServerStore
 * @deed: the deed id
 * @business: (transfer floating): the "business" section (a{sv})
 * @error: return location for a #GError
 *
 * Returns: %TRUE when written
 */
gboolean
lf_server_store_save_business(
	LfServerStore  *self,
	const gchar    *deed,
	GVariant       *business,
	GError        **error
);

/**
 * lf_server_store_load_wagons:
 * @self: an #LfServerStore
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the warden's "wagons" section
 *   (a{sv}), or %NULL with %LF_ERROR_NOT_FOUND on a realm without one
 */
GVariant *
lf_server_store_load_wagons(
	LfServerStore  *self,
	GError        **error
);

/**
 * lf_server_store_save_wagons:
 * @self: an #LfServerStore
 * @wagons: (transfer floating): the "wagons" section (a{sv})
 * @error: return location for a #GError
 *
 * Returns: %TRUE when written
 */
gboolean
lf_server_store_save_wagons(
	LfServerStore  *self,
	GVariant       *wagons,
	GError        **error
);

G_END_DECLS

#endif /* LF_SERVER_STORE_H */
