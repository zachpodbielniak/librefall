/*
 * lf-faction-table.h - the factions of FACTION.TXT with the player's reputation
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M6 contract (U6.0); implemented by U6.2 (m6-society), porting
 * Daggerfall Unity's PersistentFactionData (MIT License, Copyright (C)
 * 2009-2023 Daggerfall Workshop).  See docs/society/factions.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_FACTION_TABLE_H
#define LF_FACTION_TABLE_H

#include <glib-object.h>

#include "lf-types.h"
#include "lf-enums.h"
#include "hooks/lf-hook-bus.h"
#include "vfs/lf-vfs.h"
#include "formats/lf-faction-file.h"

G_BEGIN_DECLS

/**
 * LF_FACTION_TABLE_STATE_VERSION:
 *
 * Version of lf_faction_table_save_state()'s layout.
 */
#define LF_FACTION_TABLE_STATE_VERSION (1u)

#define LF_TYPE_FACTION_TABLE (lf_faction_table_get_type())

G_DECLARE_FINAL_TYPE(LfFactionTable, lf_faction_table, LF, FACTION_TABLE, GObject)

/**
 * LfFactionTable:
 *
 * The run-time faction data of a game: every faction of the user's
 * FACTION.TXT (#LfFactionFile) with the values that change while
 * playing, above all the player's reputation with each faction
 * (Daggerfall Unity's PersistentFactionData).  The session owns one
 * (lf_session_get_factions()); a new game resets it to the file, saves
 * carry the changed values (section "factions").
 *
 * Reputations are clamped to %LF_REPUTATION_MIN .. %LF_REPUTATION_MAX.
 * Every change emits %LF_HOOK_REPUTATION_CHANGED (kind "faction") when
 * the table has a hook bus.  Legal reputation of regions lives in
 * #LfCrimeSystem.
 */

/**
 * lf_faction_table_new:
 * @factions: (nullable): FACTION.TXT as read, %NULL for an empty table
 * @hooks: (nullable): the bus %LF_HOOK_REPUTATION_CHANGED goes to
 *
 * Copies the factions of @factions with their starting reputation.
 *
 * Returns: (transfer full): the table
 */
LfFactionTable *
lf_faction_table_new(
	LfFactionFile *factions,
	LfHookBus     *hooks
);

/**
 * lf_faction_table_new_from_vfs:
 * @vfs: the data directories
 * @hooks: (nullable): the hook bus
 * @error: return location for a #GError
 *
 * Reads FACTION.TXT from ARENA2.
 *
 * Returns: (transfer full) (nullable): the table, or %NULL with
 *   %LF_ERROR_NOT_FOUND (no FACTION.TXT) or the reader's error
 */
LfFactionTable *
lf_faction_table_new_from_vfs(
	LfVfs      *vfs,
	LfHookBus  *hooks,
	GError    **error
);

/**
 * lf_faction_table_get_count:
 * @self: an #LfFactionTable
 *
 * Returns: the number of factions
 */
guint
lf_faction_table_get_count(LfFactionTable *self);

/**
 * lf_faction_table_get_ids:
 * @self: an #LfFactionTable
 *
 * Returns: (transfer full) (element-type gint): every faction id, in
 *   file order
 */
GArray *
lf_faction_table_get_ids(LfFactionTable *self);

/**
 * lf_faction_table_get_faction:
 * @self: an #LfFactionTable
 * @id: a faction id
 *
 * The faction's current data: FACTION.TXT's fields with the run-time
 * changes (@rep is the player's reputation).
 *
 * Returns: (transfer none) (nullable): the faction, %NULL for an
 *   unknown id
 */
const LfFactionData *
lf_faction_table_get_faction(
	LfFactionTable *self,
	gint            id
);

/**
 * lf_faction_table_find:
 * @self: an #LfFactionTable
 * @name: a faction name (case-insensitive)
 *
 * Returns: the faction id, -1 when no faction has @name
 */
gint
lf_faction_table_find(
	LfFactionTable *self,
	const gchar    *name
);

/**
 * lf_faction_table_get_name:
 * @self: an #LfFactionTable
 * @id: a faction id
 *
 * Returns: (transfer none) (nullable): the faction's name
 */
const gchar *
lf_faction_table_get_name(
	LfFactionTable *self,
	gint            id
);

/**
 * lf_faction_table_get_faction_type:
 * @self: an #LfFactionTable
 * @id: a faction id
 *
 * Returns: the faction's type, %LF_FACTION_TYPE_NONE for an unknown id
 */
LfFactionType
lf_faction_table_get_faction_type(
	LfFactionTable *self,
	gint            id
);

/**
 * lf_faction_table_get_guild_group:
 * @self: an #LfFactionTable
 * @id: a faction id
 *
 * Returns: the faction's guild group, %LF_GUILD_GROUP_NONE when unknown
 */
LfGuildGroup
lf_faction_table_get_guild_group(
	LfFactionTable *self,
	gint            id
);

/**
 * lf_faction_table_get_social_group:
 * @self: an #LfFactionTable
 * @id: a faction id
 *
 * Returns: the faction's social group (an #LfSocialGroup value), -1
 *   when unknown
 */
gint
lf_faction_table_get_social_group(
	LfFactionTable *self,
	gint            id
);

/**
 * lf_faction_table_get_parent:
 * @self: an #LfFactionTable
 * @id: a faction id
 *
 * Returns: the parent faction id, 0 for a root or an unknown id
 */
gint
lf_faction_table_get_parent(
	LfFactionTable *self,
	gint            id
);

/**
 * lf_faction_table_get_region_faction:
 * @self: an #LfFactionTable
 * @region: a region index (0 .. %LF_REGION_COUNT - 1)
 *
 * The faction of a region's people (Daggerfall Unity's
 * GetRegionFaction: the province faction whose region field is
 * @region).
 *
 * Returns: the faction id, -1 when the region has none
 */
gint
lf_faction_table_get_region_faction(
	LfFactionTable *self,
	gint            region
);

/**
 * lf_faction_table_get_reputation:
 * @self: an #LfFactionTable
 * @id: a faction id
 *
 * Returns: the player's reputation with the faction, 0 for an unknown id
 */
gint
lf_faction_table_get_reputation(
	LfFactionTable *self,
	gint            id
);

/**
 * lf_faction_table_set_reputation:
 * @self: an #LfFactionTable
 * @id: a faction id
 * @value: the new reputation (clamped)
 * @reason: (nullable): why, for the hook ("quest", "crime", "script")
 *
 * Returns: %TRUE when @id is a faction
 */
gboolean
lf_faction_table_set_reputation(
	LfFactionTable *self,
	gint            id,
	gint            value,
	const gchar    *reason
);

/**
 * lf_faction_table_change_reputation:
 * @self: an #LfFactionTable
 * @id: a faction id
 * @delta: the change
 * @propagate: also change the faction's allies (half, same sign),
 *   enemies (half, opposite sign) and parent (half), as Daggerfall
 *   Unity's ChangeReputation with propagation
 * @reason: (nullable): why, for the hook
 *
 * Returns: the faction's new reputation (0 for an unknown id)
 */
gint
lf_faction_table_change_reputation(
	LfFactionTable *self,
	gint            id,
	gint            delta,
	gboolean        propagate,
	const gchar    *reason
);

/**
 * lf_faction_table_get_social_reputation:
 * @self: an #LfFactionTable
 * @social_group: an #LfSocialGroup value
 *
 * The player's standing with a social group (commoners, merchants,
 * scholars, nobility, underworld, ...), Daggerfall Unity's
 * GetReputation for the social group factions; talk reactions read it.
 *
 * Returns: the reputation, 0 for an unknown group
 */
gint
lf_faction_table_get_social_reputation(
	LfFactionTable *self,
	gint            social_group
);

/**
 * lf_faction_table_reset:
 * @self: an #LfFactionTable
 *
 * Back to FACTION.TXT's starting values (a new game).
 */
void
lf_faction_table_reset(LfFactionTable *self);

/**
 * lf_faction_table_save_state:
 * @self: an #LfFactionTable
 *
 * The changed values for a save game: `a{sv}` with "version" (u,
 * %LF_FACTION_TABLE_STATE_VERSION) and "factions" (`a(iii)`: id,
 * reputation, flags) of every faction that differs from the file.
 *
 * Returns: (transfer full): the state (not floating)
 */
GVariant *
lf_faction_table_save_state(LfFactionTable *self);

/**
 * lf_faction_table_restore_state:
 * @self: an #LfFactionTable
 * @state: a state from lf_faction_table_save_state()
 * @error: return location for a #GError
 *
 * Resets to the file, then applies @state; ids the file lacks are
 * skipped.
 *
 * Returns: %TRUE on success; %LF_ERROR_INVALID_DATA or
 *   %LF_ERROR_INCOMPATIBLE leave the table reset
 */
gboolean
lf_faction_table_restore_state(
	LfFactionTable  *self,
	GVariant        *state,
	GError         **error
);

G_END_DECLS

#endif /* LF_FACTION_TABLE_H */
