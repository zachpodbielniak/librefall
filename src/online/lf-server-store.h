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
#define LF_SERVER_STATE_FORMAT (3)

/**
 * LfServerRecordKind:
 * @LF_SERVER_RECORD_REALM: the realm record: section "realm" (name,
 *   created, motd, next entity id, protocol) and "stats" (logins, peak
 *   players) (nick "realm")
 * @LF_SERVER_RECORD_ACCOUNT: an account's record: section "profile"
 *   (display name, space, position, role, created, last seen) and
 *   "settings" (nick "account")
 * @LF_SERVER_RECORD_MOD: a server mod's state: section "state" (the mod's
 *   own text, at the version the mod declares) and "meta" (the mod's
 *   version, when it was saved) (nick "mod"; M16 U16.5)
 *
 * The kinds of stored record; each has its own chain of steps.
 */
typedef enum {
	LF_SERVER_RECORD_REALM,
	LF_SERVER_RECORD_ACCOUNT,
	LF_SERVER_RECORD_MOD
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
 * lf_server_store_get_conversions:
 * @self: an #LfServerStore
 *
 * Returns: how many records this store converted from an older format
 *   since it was opened
 */
guint
lf_server_store_get_conversions(LfServerStore *self);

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

G_END_DECLS

#endif /* LF_SERVER_STORE_H */
