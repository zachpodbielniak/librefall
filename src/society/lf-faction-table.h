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
 * the table has a hook bus.  The table also keeps the run-time politics
 * of the factions (power, allies and enemies, rulers;
 * lf_faction_table_advance()), the faction flags (a Daedra summoned),
 * and offers a per-region legal reputation store with the same hook
 * (kind "legal") that #LfCrimeSystem may use.  The player's standing
 * with the social groups is the player's own
 * (lf_player_get_reputation(), lf_faction_table_set_player()).
 */

/**
 * LfFactionTable::politics:
 * @table: the table
 * @event: what happened: "alliance-started", "alliance-ended",
 *   "rivalry-started", "rivalry-ended" or "new-ruler"
 * @faction: the faction it happened to
 * @other: the other faction (0 for "new-ruler")
 *
 * A change of lf_faction_table_advance() (Daggerfall Unity adds a
 * rumour for each: the rumour mill listens here).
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
 * @propagate: Daggerfall Unity's ChangeReputation with propagation
 *   (matched to classic): the faction's allies change by half the
 *   amount, its enemies by minus half; a knightly order changes itself
 *   and propagates to the generic knightly order; any other faction
 *   walks up to its root (the Dark Brotherhood counts as a root) and
 *   changes the whole tree below it, the full amount for the faction
 *   itself, the root and the questor factions, half for the others; a
 *   tree under a god also propagates to the generic temple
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
 * lf_faction_table_set_player:
 * @self: an #LfFactionTable
 * @player: (nullable): the player whose social group standing
 *   lf_faction_table_get_social_reputation() reports (held weakly)
 *
 * #LfGuildManager keeps the session's player attached every tick.
 */
void
lf_faction_table_set_player(
	LfFactionTable *self,
	LfPlayer       *player
);

/**
 * lf_faction_table_get_children:
 * @self: an #LfFactionTable
 * @id: a faction id
 *
 * Returns: (transfer full) (element-type gint): the direct children,
 *   in file order (empty for an unknown id)
 */
GArray *
lf_faction_table_get_children(
	LfFactionTable *self,
	gint            id
);

/**
 * lf_faction_table_find_factions:
 * @self: an #LfFactionTable
 * @type: a faction type, -1 for any
 * @social_group: a social group, -1 for any
 * @guild_group: a guild group, -1 for any
 * @region: a 0-based region, -1 for any
 *
 * Daggerfall Unity's FindFactions.
 *
 * Returns: (transfer full) (element-type gint): the matching ids, in
 *   file order
 */
GArray *
lf_faction_table_find_factions(
	LfFactionTable *self,
	gint            type,
	gint            social_group,
	gint            guild_group,
	gint            region
);

/**
 * lf_faction_table_find_by_type_and_region:
 * @self: an #LfFactionTable
 * @type: a faction type
 * @region: a 0-based region
 *
 * Daggerfall Unity's FindFactionByTypeAndRegion: the faction of @type
 * in @region, else the last faction of @type without a region (the
 * random ruler).
 *
 * Returns: the id, -1 when none matches
 */
gint
lf_faction_table_find_by_type_and_region(
	LfFactionTable *self,
	gint            type,
	gint            region
);

/**
 * lf_faction_table_get_parent_group:
 * @self: an #LfFactionTable
 * @id: a faction id
 *
 * Daggerfall Unity's GetParentGroupFaction: the nearest ancestor (or
 * @id itself) that is a group, a province or a temple, or the root.
 *
 * Returns: the id, 0 for an unknown id
 */
gint
lf_faction_table_get_parent_group(
	LfFactionTable *self,
	gint            id
);

/**
 * lf_faction_table_get_power:
 * @self: an #LfFactionTable
 * @id: a faction id
 *
 * Returns: the faction's power (1 .. 100 once changed), 0 when unknown
 */
gint
lf_faction_table_get_power(
	LfFactionTable *self,
	gint            id
);

/**
 * lf_faction_table_change_power:
 * @self: an #LfFactionTable
 * @id: a faction id
 * @delta: the change
 *
 * Daggerfall Unity's ChangePower: the power, clamped to 1 .. 100.
 *
 * Returns: %TRUE when @id is a faction
 */
gboolean
lf_faction_table_change_power(
	LfFactionTable *self,
	gint            id,
	gint            delta
);

/**
 * lf_faction_table_get_flag:
 * @self: an #LfFactionTable
 * @id: a faction id
 * @flag: a flag bit (0x10 ruler immune, 0x40 summoned)
 *
 * Returns: %TRUE when the faction has @flag
 */
gboolean
lf_faction_table_get_flag(
	LfFactionTable *self,
	gint            id,
	gint            flag
);

/**
 * lf_faction_table_set_flag:
 * @self: an #LfFactionTable
 * @id: a faction id
 * @flag: a flag bit
 * @on: set or clear it
 *
 * Returns: %TRUE when @id is a faction
 */
gboolean
lf_faction_table_set_flag(
	LfFactionTable *self,
	gint            id,
	gint            flag,
	gboolean        on
);

/**
 * lf_faction_table_set_ruler:
 * @self: an #LfFactionTable
 * @id: a faction id
 * @ruler: the ruler type (MacroHelper's ruler titles)
 *
 * Daggerfall Unity's SetRulerType.
 *
 * Returns: %TRUE when @id is a faction
 */
gboolean
lf_faction_table_set_ruler(
	LfFactionTable *self,
	gint            id,
	gint            ruler
);

/**
 * lf_faction_table_get_ruler_data:
 * @self: an #LfFactionTable
 * @id: a faction id
 * @power_bonus: (out) (optional): the ruler's power bonus (20 .. 70)
 * @name_seed: (out) (optional): the ruler's name seed (MacroHelper
 *   names the old ruler from the high half, the new from the low)
 *
 * Returns: %TRUE when @id is a faction
 */
gboolean
lf_faction_table_get_ruler_data(
	LfFactionTable *self,
	gint            id,
	gint           *power_bonus,
	guint32        *name_seed
);

/**
 * lf_faction_table_is_ally:
 * @self: an #LfFactionTable
 * @id: a faction id
 * @other: another faction id
 *
 * Returns: %TRUE when @other is one of @id's allies
 */
gboolean
lf_faction_table_is_ally(
	LfFactionTable *self,
	gint            id,
	gint            other
);

/**
 * lf_faction_table_is_enemy:
 * @self: an #LfFactionTable
 * @id: a faction id
 * @other: another faction id
 *
 * Returns: %TRUE when @other is one of @id's enemies
 */
gboolean
lf_faction_table_is_enemy(
	LfFactionTable *self,
	gint            id,
	gint            other
);

/**
 * lf_faction_table_start_allies:
 * @self: an #LfFactionTable
 * @id: a faction id
 * @slot: @id's ally slot (0 .. 2) that takes @other
 * @other: the new ally; it takes @id into its first free slot
 *
 * Returns: %TRUE when both are factions
 */
gboolean
lf_faction_table_start_allies(
	LfFactionTable *self,
	gint            id,
	gint            slot,
	gint            other
);

/**
 * lf_faction_table_end_allies:
 * @self: an #LfFactionTable
 * @id: a faction id
 * @other: another faction id
 *
 * Returns: %TRUE when both are factions
 */
gboolean
lf_faction_table_end_allies(
	LfFactionTable *self,
	gint            id,
	gint            other
);

/**
 * lf_faction_table_start_enemies:
 * @self: an #LfFactionTable
 * @id: a faction id
 * @slot: @id's enemy slot (0 .. 2) that takes @other
 * @other: the new enemy; it takes @id into its first free slot
 *
 * Returns: %TRUE when both are factions
 */
gboolean
lf_faction_table_start_enemies(
	LfFactionTable *self,
	gint            id,
	gint            slot,
	gint            other
);

/**
 * lf_faction_table_end_enemies:
 * @self: an #LfFactionTable
 * @id: a faction id
 * @other: another faction id
 *
 * Returns: %TRUE when both are factions
 */
gboolean
lf_faction_table_end_enemies(
	LfFactionTable *self,
	gint            id,
	gint            other
);

/**
 * lf_faction_table_get_relation:
 * @self: an #LfFactionTable
 * @id: a faction id
 * @other: another faction id
 *
 * Daggerfall Unity's GetFaction2RelationToFaction1.
 *
 * Returns: -1 unrelated, 0 the same faction, 1 @other is an ancestor of
 *   @id, 2 both share an ancestor, 3 @other is a descendant of @id
 */
gint
lf_faction_table_get_relation(
	LfFactionTable *self,
	gint            id,
	gint            other
);

/**
 * lf_faction_table_is_related:
 * @self: an #LfFactionTable
 * @id: a faction id
 * @other: another faction id
 *
 * Daggerfall Unity's IsFaction2RelatedToFaction1: related by the tree,
 * an ally or an enemy of @id or of one of its ancestors.
 *
 * Returns: %TRUE when related
 */
gboolean
lf_faction_table_is_related(
	LfFactionTable *self,
	gint            id,
	gint            other
);

/**
 * lf_faction_table_count_common_relations:
 * @self: an #LfFactionTable
 * @id: a faction id
 * @other: another faction id
 *
 * Daggerfall Unity's GetNumberOfCommonAlliesAndEnemies.
 *
 * Returns: the allies and enemies the two share
 */
gint
lf_faction_table_count_common_relations(
	LfFactionTable *self,
	gint            id,
	gint            other
);

/**
 * lf_faction_table_advance:
 * @self: an #LfFactionTable
 * @minutes: the classic minute the game clock reached
 * @random: (nullable): the rolls' source (the session's); %NULL only
 *   moves the bookkeeping
 *
 * The faction politics of PlayerEntity.RegionPowerAndConditionsUpdate
 * for every boundary crossed since the last call: every 7 days each
 * province, group and subgroup gains or loses power (parent, allies,
 * enemies, ruler bonus); every 38 days alliances and rivalries may end
 * or start and rulers may change, each change emitting
 * #LfFactionTable::politics.  The first call (and the first after a
 * reset) only remembers @minutes.  Regional conditions (wars, famine,
 * plague) are not simulated.
 *
 * Returns: the number of boundaries handled
 */
guint
lf_faction_table_advance(
	LfFactionTable *self,
	guint32         minutes,
	LfRandom       *random
);

/**
 * lf_faction_table_get_legal_reputation:
 * @self: an #LfFactionTable
 * @region: a region index (0 .. %LF_REGION_COUNT - 1)
 *
 * The legal reputation store of the regions (DFU
 * PlayerEntity.RegionData.LegalRep), offered to #LfCrimeSystem.
 *
 * Returns: the reputation, 0 for a region out of range
 */
gint
lf_faction_table_get_legal_reputation(
	LfFactionTable *self,
	gint            region
);

/**
 * lf_faction_table_change_legal_reputation:
 * @self: an #LfFactionTable
 * @region: a region index
 * @delta: the change (the result is clamped to
 *   %LF_REPUTATION_MIN .. %LF_REPUTATION_MAX)
 * @reason: (nullable): why, for the hook ("crime", "court")
 *
 * Emits %LF_HOOK_REPUTATION_CHANGED (kind "legal") when the value
 * changed.
 *
 * Returns: the new legal reputation, 0 for a region out of range
 */
gint
lf_faction_table_change_legal_reputation(
	LfFactionTable *self,
	gint            region,
	gint            delta,
	const gchar    *reason
);

/**
 * lf_faction_table_reset:
 * @self: an #LfFactionTable
 *
 * Back to FACTION.TXT's starting values (a new game): reputations,
 * flags, politics and the legal reputations (DFU ZeroAllReputations).
 */
void
lf_faction_table_reset(LfFactionTable *self);

/**
 * lf_faction_table_save_state:
 * @self: an #LfFactionTable
 *
 * The changed values for a save game: `a{sv}` with "version" (u,
 * %LF_FACTION_TABLE_STATE_VERSION) and "factions" (`a(iii)`: id,
 * reputation, flags) of every faction that differs from the file, plus
 * "politics" (`a(iiiiiiiiiu)`: id, power, ruler, ally 1 .. 3,
 * enemy 1 .. 3, ruler power bonus, ruler name seed) of every faction
 * whose politics changed, "legal" (`ai`, %LF_REGION_COUNT legal
 * reputations) and "politics-time" (u, the classic minute the politics
 * were last advanced to).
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
