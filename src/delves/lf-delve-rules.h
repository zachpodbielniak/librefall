/*
 * lf-delve-rules.h - the rules of delves: tiers, affixes, layouts, the
 *                    week, keys, the journey and the companion
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M12 unit U12.5 (docs/delves/delves.org).  Pure functions and tables,
 * no session: what a tier does to a delve's foes and rewards, the
 * week's affixes and its bountiful delve, how a delve's few blocks are
 * chosen from a dungeon (a connected subset where they lie, or laid out
 * anew around the entrance) and checked, which tiers are open, what the
 * journey gives, and how the companion levels and what its talents do.
 * #LfDelves (lf-delves.h) plays them.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_DELVE_RULES_H
#define LF_DELVE_RULES_H

#include <glib-object.h>

#include "lf-types.h"
#include "formats/lf-maps-file.h"
#include "items/lf-item-tier.h"

G_BEGIN_DECLS

/**
 * LF_DELVE_MIN_TIER:
 * The lowest tier.
 */
#define LF_DELVE_MIN_TIER (1)

/**
 * LF_DELVE_MAX_TIER:
 * The highest tier.
 */
#define LF_DELVE_MAX_TIER (11)

/**
 * LF_DELVE_FREE_TIERS:
 * Tiers open from the start; a higher tier opens when the one below it
 * was completed.
 */
#define LF_DELVE_FREE_TIERS (3)

/**
 * LF_DELVE_KEY_TIER:
 * The lowest tier whose entry costs a key.
 */
#define LF_DELVE_KEY_TIER (9)

/**
 * LF_DELVE_KEY_EARN_TIER:
 * The lowest tier whose completion earns a key.
 */
#define LF_DELVE_KEY_EARN_TIER (4)

/**
 * LF_DELVE_MAX_KEYS:
 * Keys held at most.
 */
#define LF_DELVE_MAX_KEYS (5)

/**
 * LF_DELVE_MAX_SIZE:
 * The most interior blocks a delve has.
 */
#define LF_DELVE_MAX_SIZE (4)

/**
 * LF_DELVE_MAX_PARTY:
 * Members a delve run takes (the player alone until M19's groups).
 */
#define LF_DELVE_MAX_PARTY (5)

/**
 * LF_DELVE_WEEK_DAYS:
 * Days of a delve week (the affixes and the bountiful delve change).
 */
#define LF_DELVE_WEEK_DAYS (7)

/**
 * LF_DELVE_JOURNEY_LEVEL_XP:
 * Journey experience per journey level.
 */
#define LF_DELVE_JOURNEY_LEVEL_XP (500)

/**
 * LF_DELVE_JOURNEY_MAX_LEVEL:
 * The highest journey level.
 */
#define LF_DELVE_JOURNEY_MAX_LEVEL (20)

/**
 * LF_DELVE_COMPANION_MAX_LEVEL:
 * The highest companion level.
 */
#define LF_DELVE_COMPANION_MAX_LEVEL (40)

/**
 * LF_DELVE_TALENT_MAX_RANK:
 * The highest rank of a talent.
 */
#define LF_DELVE_TALENT_MAX_RANK (3)

/**
 * LfDelveLayoutKind:
 * @LF_DELVE_LAYOUT_KIND_SUBSET: a connected few of the dungeon's own
 *   blocks, where they lie, closed by border blocks
 * @LF_DELVE_LAYOUT_KIND_GENERATED: the entrance block and blocks drawn
 *   from the dungeon's own interior blocks, laid out anew around it
 *   (Daggerfall Online's generated dungeons), closed by border blocks
 *
 * How a delve's blocks are chosen (`delves.layout`).
 */
typedef enum {
	LF_DELVE_LAYOUT_KIND_SUBSET,
	LF_DELVE_LAYOUT_KIND_GENERATED
} LfDelveLayoutKind;

GType lf_delve_layout_kind_get_type(void) G_GNUC_CONST;
#define LF_TYPE_DELVE_LAYOUT_KIND (lf_delve_layout_kind_get_type())

/**
 * LfDelveAffix:
 * @LF_DELVE_AFFIX_CHAMPIONS: twice the champions, half again the elites
 * @LF_DELVE_AFFIX_FIRE_AURA: every special foe burns (fire aura), and a
 *   tenth of the plain foes become champions with it
 * @LF_DELVE_AFFIX_DARKNESS: the delve is darker (half its ambient light)
 * @LF_DELVE_AFFIX_FORTIFIED: foes have a quarter more health
 * @LF_DELVE_AFFIX_FRENZIED: foes deal a fifth more damage
 * @LF_DELVE_AFFIX_SWIFT: foes are faster (+20 Speed)
 *
 * Delve-wide modifiers; a week draws two (lf_delve_week_affixes()).
 */
typedef enum {
	LF_DELVE_AFFIX_CHAMPIONS,
	LF_DELVE_AFFIX_FIRE_AURA,
	LF_DELVE_AFFIX_DARKNESS,
	LF_DELVE_AFFIX_FORTIFIED,
	LF_DELVE_AFFIX_FRENZIED,
	LF_DELVE_AFFIX_SWIFT
} LfDelveAffix;

GType lf_delve_affix_get_type(void) G_GNUC_CONST;
#define LF_TYPE_DELVE_AFFIX (lf_delve_affix_get_type())

/**
 * LF_DELVE_AFFIX_COUNT:
 * Number of #LfDelveAffix values.
 */
#define LF_DELVE_AFFIX_COUNT (6)

/**
 * LfDelveRole:
 * @LF_DELVE_ROLE_HEALER: heals the player and itself
 * @LF_DELVE_ROLE_TANK: draws the foes' blows and takes them
 * @LF_DELVE_ROLE_DAMAGE: deals more damage
 *
 * The delve companion's role, chosen by the player.
 */
typedef enum {
	LF_DELVE_ROLE_HEALER,
	LF_DELVE_ROLE_TANK,
	LF_DELVE_ROLE_DAMAGE
} LfDelveRole;

GType lf_delve_role_get_type(void) G_GNUC_CONST;
#define LF_TYPE_DELVE_ROLE (lf_delve_role_get_type())

/**
 * LfDelveTier:
 * @tier: the tier, 1 .. 11
 * @level_offset: foes' level is the player's plus this (at least 1)
 * @health_scale: the factor on a foe's health
 * @damage_scale: the factor on a foe's damage
 * @elite_chance: per mille of foes made elites
 * @champion_chance: per mille of foes made champions
 * @item_level: the item level of the rewards
 * @reward_tier: the gear tier of the rewards
 * @pieces: reward pieces
 * @gold: reward gold
 * @journey_xp: journey experience for a completion
 * @companion_xp: companion experience for a completion
 * @affixes: the week's affixes in force (0, 1 or 2)
 *
 * One row of the tier table (lf_delve_tier_get()).
 */
typedef struct {
	gint        tier;
	gint        level_offset;
	gdouble     health_scale;
	gdouble     damage_scale;
	gint        elite_chance;
	gint        champion_chance;
	gint        item_level;
	LfItemTier  reward_tier;
	gint        pieces;
	gint        gold;
	gint        journey_xp;
	gint        companion_xp;
	gint        affixes;
} LfDelveTier;

/**
 * lf_delve_tier_get:
 * @tier: a tier (clamped to 1 .. 11)
 * @out: (out caller-allocates): the row
 *
 * The tier table: harder foes, more special foes and better rewards
 * with every tier (docs/delves/delves.org, "Tiers").
 */
void
lf_delve_tier_get(
	gint         tier,
	LfDelveTier *out
);

/**
 * lf_delve_tier_foe_level:
 * @tier: a tier
 * @player_level: the player's level
 * @base_level: the foe's own level
 *
 * Returns: the level a delve foe stands at: the higher of its own and
 *   the player's plus the tier's offset, 1 .. 100
 */
gint
lf_delve_tier_foe_level(
	gint tier,
	gint player_level,
	gint base_level
);

/**
 * lf_delve_party_health_scale:
 * @party: members of the run, 1 .. %LF_DELVE_MAX_PARTY
 *
 * Returns: the factor on foes' health for a party (1 alone, +0.6 a
 *   member; the API M19's groups enter through)
 */
gdouble
lf_delve_party_health_scale(guint party);

/**
 * lf_delve_foe_health_scale:
 * @tier: a tier
 * @party: members of the run
 * @affixes: the run's affixes
 * @keeper: the delve's keeper (twice the health)
 *
 * Returns: the factor on a delve foe's health: the tier's, the party's,
 *   a quarter more with fortified
 */
gdouble
lf_delve_foe_health_scale(
	gint     tier,
	guint    party,
	guint    affixes,
	gboolean keeper
);

/**
 * lf_delve_foe_damage_scale:
 * @tier: a tier
 * @affixes: the run's affixes
 *
 * Returns: the factor on a delve foe's damage: the tier's, a fifth more
 *   with frenzied (an elite's or champion's own factor multiplies it)
 */
gdouble
lf_delve_foe_damage_scale(
	gint  tier,
	guint affixes
);

/**
 * lf_delve_affix_get_name:
 * @affix: an affix
 *
 * Returns: (transfer none): its name for windows ("Fire Aura")
 */
const gchar *
lf_delve_affix_get_name(LfDelveAffix affix);

/**
 * lf_delve_affixes_to_string:
 * @mask: affixes (`1 << #LfDelveAffix` each)
 *
 * Returns: (transfer full): their nicks, comma separated ("" for none)
 */
gchar *
lf_delve_affixes_to_string(guint mask);

/**
 * lf_delve_affixes_from_string:
 * @text: nicks, comma separated ("" for none)
 * @out_mask: (out): the affixes
 * @error: return location for a #GError
 *
 * Returns: %TRUE on success; %LF_ERROR_INVALID_DATA for an unknown nick
 */
gboolean
lf_delve_affixes_from_string(
	const gchar  *text,
	guint        *out_mask,
	GError      **error
);

/**
 * lf_delve_week_of_seconds:
 * @seconds: game seconds since year 0 (lf_world_time_to_seconds())
 *
 * Returns: the delve week
 */
guint
lf_delve_week_of_seconds(guint64 seconds);

/**
 * lf_delve_week_affixes:
 * @week: a delve week
 *
 * The week's two affixes, two different ones drawn from a stream
 * seeded by @week alone: the same for everybody that week.
 *
 * Returns: the two affixes (`1 << #LfDelveAffix` each)
 */
guint
lf_delve_week_affixes(guint week);

/**
 * lf_delve_affixes_for_tier:
 * @week_affixes: the week's affixes (lf_delve_week_affixes())
 * @week: the week they were drawn for (decides which comes first)
 * @tier: a tier
 *
 * Returns: the affixes in force at @tier: none below tier 4, the week's
 *   first from tier 4, both from tier 8
 */
guint
lf_delve_affixes_for_tier(
	guint week_affixes,
	guint week,
	gint  tier
);

/**
 * lf_delve_week_bountiful:
 * @week: a delve week
 * @region: a region index
 * @n_sites: delves of the region
 *
 * Returns: the index (0 .. @n_sites - 1) of the region's bountiful delve
 *   that week, -1 without sites
 */
gint
lf_delve_week_bountiful(
	guint week,
	gint  region,
	guint n_sites
);

/**
 * lf_delve_layout_seed:
 * @map_id: the dungeon's map id
 * @week: a delve week
 *
 * Returns: the seed of the dungeon's delve layout that week
 */
guint32
lf_delve_layout_seed(
	gint32 map_id,
	guint  week
);

/**
 * lf_delve_layout_build:
 * @blocks: (array length=n_blocks): a dungeon's classic layout
 * @n_blocks: blocks in @blocks
 * @kind: subset or generated
 * @size: interior blocks wanted, 1 .. %LF_DELVE_MAX_SIZE
 * @seed: the stream's seed (lf_delve_layout_seed())
 * @out_n_blocks: (out): blocks returned
 * @error: return location for a #GError
 *
 * A delve's blocks.  Subset: the starting block and, grown from it one
 * grid neighbour at a time, more of the dungeon's interior blocks where
 * they lie.  Generated: the starting block at its place and blocks drawn
 * from the dungeon's other interior blocks (never one twice while
 * others are left) on cells grown from it.  Either way every open side
 * of an interior block is closed by a border block: the dungeon's own
 * when one lies there, else one drawn from its border blocks.  The same
 * arguments always give the same layout.  Block names are interned
 * (g_intern_string()), so the layout outlives @blocks.
 *
 * Returns: (transfer full) (nullable) (array length=out_n_blocks): the
 *   layout; %NULL with %LF_ERROR_INVALID_DATA when @blocks has no
 *   interior or no border block
 */
LfDungeonBlock *
lf_delve_layout_build(
	const LfDungeonBlock  *blocks,
	guint                  n_blocks,
	LfDelveLayoutKind      kind,
	guint                  size,
	guint32                seed,
	guint                 *out_n_blocks,
	GError               **error
);

/**
 * lf_delve_layout_is_connected:
 * @blocks: (array length=n_blocks): a layout
 * @n_blocks: blocks in @blocks
 *
 * Whether a layout is one closed, connected delve: exactly one starting
 * block, no two blocks on one cell, every block reachable from the
 * starting block over grid neighbours, and every interior block with a
 * block on all four sides.
 *
 * Returns: %TRUE when it is
 */
gboolean
lf_delve_layout_is_connected(
	const LfDungeonBlock *blocks,
	guint                 n_blocks
);

/**
 * lf_delve_layout_count_interior:
 * @blocks: (array length=n_blocks): a layout
 * @n_blocks: blocks in @blocks
 *
 * Returns: its interior (not border) blocks
 */
guint
lf_delve_layout_count_interior(
	const LfDungeonBlock *blocks,
	guint                 n_blocks
);

/**
 * lf_delve_tier_is_open:
 * @tier: a tier
 * @best_completed: the highest tier completed so far (0: none)
 *
 * Returns: %TRUE when @tier may be entered: tiers 1 .. 3 always, a
 *   higher one once the tier below it was completed
 */
gboolean
lf_delve_tier_is_open(
	gint tier,
	gint best_completed
);

/**
 * lf_delve_tier_needs_key:
 * @tier: a tier
 *
 * Returns: %TRUE when entering @tier costs a key (tier 9 and up)
 */
gboolean
lf_delve_tier_needs_key(gint tier);

/**
 * lf_delve_journey_level:
 * @xp: journey experience
 *
 * Returns: the journey level, 0 .. %LF_DELVE_JOURNEY_MAX_LEVEL
 */
gint
lf_delve_journey_level(gint64 xp);

/**
 * lf_delve_journey_reward:
 * @level: a journey level reached, 1 .. 20
 * @out_gold: (out) (optional): gold
 * @out_keys: (out) (optional): keys
 * @out_tier: (out) (optional): the tier of a journey cache piece
 *   (%LF_ITEM_TIER_NONE for none)
 *
 * What reaching a journey level gives: gold every level, a key every
 * second level, a cache piece every fifth (rare, epic from 10, legendary
 * at 20).
 */
void
lf_delve_journey_reward(
	gint        level,
	gint       *out_gold,
	gint       *out_keys,
	LfItemTier *out_tier
);

/**
 * lf_delve_companion_level:
 * @xp: companion experience
 *
 * Returns: the companion's level, 1 .. 40: level n needs
 *   50 n (n - 1) + 100 (n - 1) experience in all
 */
gint
lf_delve_companion_level(gint64 xp);

/**
 * lf_delve_companion_xp_for_level:
 * @level: a companion level, 1 .. 40
 *
 * Returns: the experience the level needs in all (0 for level 1)
 */
gint64
lf_delve_companion_xp_for_level(gint level);

/**
 * lf_delve_companion_talent_points:
 * @level: a companion level
 *
 * Returns: the talent points it has earned (one a level from level 2)
 */
gint
lf_delve_companion_talent_points(gint level);

/**
 * LF_DELVE_TALENT_COUNT:
 * Talents in the table: three of every role.
 */
#define LF_DELVE_TALENT_COUNT (9)

/**
 * lf_delve_talent_count:
 *
 * Returns: talents in the table (lf_delve_talent_get_id())
 */
guint
lf_delve_talent_count(void);

/**
 * lf_delve_talent_get_id:
 * @index: a talent, below lf_delve_talent_count()
 *
 * Returns: (transfer none) (nullable): its id ("mending")
 */
const gchar *
lf_delve_talent_get_id(guint index);

/**
 * lf_delve_talent_find:
 * @id: a talent id
 *
 * Returns: its index, -1 for an unknown id
 */
gint
lf_delve_talent_find(const gchar *id);

/**
 * lf_delve_talent_get_name:
 * @index: a talent
 *
 * Returns: (transfer none) (nullable): its name ("Mending")
 */
const gchar *
lf_delve_talent_get_name(guint index);

/**
 * lf_delve_talent_get_description:
 * @index: a talent
 *
 * Returns: (transfer none) (nullable): what a rank does
 */
const gchar *
lf_delve_talent_get_description(guint index);

/**
 * lf_delve_talent_get_role:
 * @index: a talent
 *
 * Returns: the role it belongs to (it works only in that role)
 */
LfDelveRole
lf_delve_talent_get_role(guint index);

/**
 * LfDelveCompanionStats:
 * @level: the companion's level
 * @max_health: its health
 * @damage_scale: the factor on its blows
 * @damage_taken: the factor on blows it takes
 * @heal_fraction: the share of the player's (and its own) health a heal
 *   restores (healer; 0 otherwise)
 * @heal_seconds: seconds between heals
 * @taunt_seconds: seconds between taunts (tank; 0 otherwise)
 * @taunt_range: metres a taunt reaches
 * @player_ward: the factor on blows the player takes while it lives
 *
 * What the companion is at a level, in a role, with its talents
 * (lf_delve_companion_stats()).
 */
typedef struct {
	gint    level;
	gint    max_health;
	gdouble damage_scale;
	gdouble damage_taken;
	gdouble heal_fraction;
	gdouble heal_seconds;
	gdouble taunt_seconds;
	gfloat  taunt_range;
	gdouble player_ward;
} LfDelveCompanionStats;

/**
 * lf_delve_companion_stats:
 * @role: its role
 * @level: its level
 * @ranks: (array fixed-size=9) (nullable): the rank of every talent
 *   (%LF_DELVE_TALENT_COUNT entries); %NULL for none
 * @out: (out caller-allocates): the stats
 *
 * The companion's numbers; talents of another role do nothing.
 */
void
lf_delve_companion_stats(
	LfDelveRole            role,
	gint                   level,
	const gint            *ranks,
	LfDelveCompanionStats *out
);

/**
 * lf_delve_companion_mobile_id:
 * @role: a role
 *
 * Returns: the class enemy that stands for the companion (a Healer, a
 *   Knight or a Barbarian)
 */
gint
lf_delve_companion_mobile_id(LfDelveRole role);

/**
 * LfDelveKeeper:
 * @dungeon: the #LfDungeonType it keeps
 * @mobile_id: the kind it stands as (its body; when that kind cannot be
 *   spawned the delve's own keeper kind stands in, with the rest kept)
 * @minion_id: the kind it calls at half health
 * @name: its name ("Gorbash Ironmaw")
 * @affixes: its champion powers (#LfFoeAffix bits)
 * @health_scale: its health on top of a keeper's
 * @damage_scale: its blows on top of a keeper's
 *
 * A hand-made delve keeper (G9, delves.hand-made-keepers): one for each
 * kind of dungeon, our own names and numbers.  At half health it calls
 * %LF_DELVE_KEEPER_MINIONS of @minion_id to its side (once).
 */
typedef struct {
	LfDungeonType  dungeon;
	gint           mobile_id;
	gint           minion_id;
	const gchar   *name;
	guint          affixes;
	gdouble        health_scale;
	gdouble        damage_scale;
} LfDelveKeeper;

/**
 * LF_DELVE_KEEPER_MINIONS:
 * The minions a hand-made keeper calls at half health.
 */
#define LF_DELVE_KEEPER_MINIONS (2)

/**
 * lf_delve_keeper_for_dungeon:
 * @dungeon: a dungeon's type
 *
 * Returns: (nullable): the hand-made keeper of that kind of dungeon
 *   (static), %NULL for %LF_DUNGEON_TYPE_NO_DUNGEON or an unknown type
 */
const LfDelveKeeper *
lf_delve_keeper_for_dungeon(LfDungeonType dungeon);

/**
 * lf_delve_keeper_count:
 *
 * Returns: the number of hand-made keepers (one a dungeon type)
 */
guint
lf_delve_keeper_count(void);

G_END_DECLS

#endif /* LF_DELVE_RULES_H */
