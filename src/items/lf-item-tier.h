/*
 * lf-item-tier.h - gear tiers and affix kinds (M11)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M11 unit U11.1 (docs/items/tiers.org).  The tier ladder in World of
 * Warcraft's colours and the kinds of affixes a tier rolls.  The values
 * are saved with every item (nicks), so they are append-only.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_ITEM_TIER_H
#define LF_ITEM_TIER_H

#include <glib-object.h>

G_BEGIN_DECLS

/**
 * LfItemTier:
 * @LF_ITEM_TIER_NONE: never rolled: a classic item (loot.tiers off, a
 *   shop's or a quest's item); lists and names stay Daggerfall's
 * @LF_ITEM_TIER_POOR: grey: worn or shoddy, sells for little, the junk
 *   filter's target
 * @LF_ITEM_TIER_COMMON: white: a plain item
 * @LF_ITEM_TIER_UNCOMMON: green: one or two affixes
 * @LF_ITEM_TIER_RARE: blue: three affixes with a prefix and a suffix,
 *   maybe a socket
 * @LF_ITEM_TIER_EPIC: purple: four affixes, sockets, maybe a set piece
 * @LF_ITEM_TIER_LEGENDARY: orange: a named record with its own affixes
 *   and powers
 * @LF_ITEM_TIER_ARTIFACT: gold: Daggerfall's artifacts (never rolled)
 *
 * The gear tiers (M11).  The nicks are the stable names saves, YAML
 * and scripts use ("poor" .. "artifact").
 */
typedef enum {
	LF_ITEM_TIER_NONE = 0,
	LF_ITEM_TIER_POOR,
	LF_ITEM_TIER_COMMON,
	LF_ITEM_TIER_UNCOMMON,
	LF_ITEM_TIER_RARE,
	LF_ITEM_TIER_EPIC,
	LF_ITEM_TIER_LEGENDARY,
	LF_ITEM_TIER_ARTIFACT
} LfItemTier;

/**
 * LF_ITEM_TIER_COUNT:
 *
 * The number of #LfItemTier values (including %LF_ITEM_TIER_NONE).
 */
#define LF_ITEM_TIER_COUNT (8)

GType lf_item_tier_get_type(void) G_GNUC_CONST;
#define LF_TYPE_ITEM_TIER (lf_item_tier_get_type())

/**
 * LfAffixKind:
 * @LF_AFFIX_KIND_DAMAGE: per cent more weapon damage (read at every hit)
 * @LF_AFFIX_KIND_ARMOR: armour points added to the piece's own armour
 * @LF_AFFIX_KIND_ATTRIBUTE: points of the attribute named by the affix's
 *   parameter (#LfAttribute), while worn
 * @LF_AFFIX_KIND_SKILL: points of the skill named by the parameter
 *   (#LfSkill), while worn
 * @LF_AFFIX_KIND_LIGHTNESS: per cent less weight (set on the item)
 * @LF_AFFIX_KIND_DURABILITY: per cent more condition (set on the item)
 * @LF_AFFIX_KIND_WORTH: per cent more value (set on the item)
 * @LF_AFFIX_KIND_RESISTANCE: points of the resistance named by the
 *   parameter (#LfResistElement), while worn
 *
 * What an affix changes (M11).  Negative values are curses.  The nicks
 * are saved with every affix.
 */
typedef enum {
	LF_AFFIX_KIND_DAMAGE = 0,
	LF_AFFIX_KIND_ARMOR,
	LF_AFFIX_KIND_ATTRIBUTE,
	LF_AFFIX_KIND_SKILL,
	LF_AFFIX_KIND_LIGHTNESS,
	LF_AFFIX_KIND_DURABILITY,
	LF_AFFIX_KIND_WORTH,
	LF_AFFIX_KIND_RESISTANCE
} LfAffixKind;

GType lf_affix_kind_get_type(void) G_GNUC_CONST;
#define LF_TYPE_AFFIX_KIND (lf_affix_kind_get_type())

/**
 * LfGearSource:
 * @LF_GEAR_SOURCE_CORPSE: a foe's body
 * @LF_GEAR_SOURCE_TREASURE: a treasure pile
 * @LF_GEAR_SOURCE_BOSS: a boss's body (a Daedra, or a foe of level 18
 *   and more)
 * @LF_GEAR_SOURCE_SCRIPT: a roll asked for by a script or a mod
 *
 * Where a tier roll comes from: the source scales the odds, never the
 * player (DFO's rarity ladder keeps Unleveled Loot's law).
 */
typedef enum {
	LF_GEAR_SOURCE_CORPSE = 0,
	LF_GEAR_SOURCE_TREASURE,
	LF_GEAR_SOURCE_BOSS,
	LF_GEAR_SOURCE_SCRIPT
} LfGearSource;

GType lf_gear_source_get_type(void) G_GNUC_CONST;
#define LF_TYPE_GEAR_SOURCE (lf_gear_source_get_type())

/**
 * lf_item_tier_get_color:
 * @tier: a tier
 * @out_r: (out) (optional): red, 0 .. 1
 * @out_g: (out) (optional): green, 0 .. 1
 * @out_b: (out) (optional): blue, 0 .. 1
 *
 * World of Warcraft's item quality colours: poor #9d9d9d, common
 * #ffffff, uncommon #1eff00, rare #0070dd, epic #a335ee, legendary
 * #ff8000, artifact #e6cc80.  %LF_ITEM_TIER_NONE is the classic
 * white.
 */
void
lf_item_tier_get_color(
	LfItemTier  tier,
	gfloat     *out_r,
	gfloat     *out_g,
	gfloat     *out_b
);

/**
 * lf_item_tier_get_label:
 * @tier: a tier
 *
 * Returns: the tier's display name ("Poor" .. "Artifact", "" for none),
 *   static
 */
const gchar *
lf_item_tier_get_label(LfItemTier tier);

/**
 * lf_item_tier_from_nick:
 * @nick: a nick ("poor" .. "artifact", "none")
 * @out_tier: (out): the tier
 *
 * Returns: %TRUE when @nick names a tier
 */
gboolean
lf_item_tier_from_nick(
	const gchar *nick,
	LfItemTier  *out_tier
);

G_END_DECLS

#endif /* LF_ITEM_TIER_H */
