/*
 * lf-group-scale.h - how big content scales to the players who run it
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M19 unit U19.4 (docs/bigcontent/scaling.org).  One set of rules for
 * the super dungeons, the Elite Gates, the sea serpent and the shared
 * world quests, offline (a party of one, or a party size a script or
 * option names) and on the server (the size of the group that started
 * the run): the foes' health and damage grow with the content's level
 * (the Oblivion gates' rule, lf_gates_scale()) and with every player
 * past the first, the foes come in greater numbers, and the loot
 * grows.  Pure: no session, no I/O.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_GROUP_SCALE_H
#define LF_GROUP_SCALE_H

#include <glib-object.h>

#include "lf-types.h"

G_BEGIN_DECLS

/**
 * LF_GROUP_SCALE_MAX_PARTY:
 *
 * The largest group the scaling knows (a raid); larger sizes count as
 * this.
 */
#define LF_GROUP_SCALE_MAX_PARTY (40)

/**
 * LfGroupScale:
 * @party_size: the players the content was scaled for (1 .. 40)
 * @health: multiplier of every foe's health
 * @damage: multiplier of every foe's damage
 * @foes: multiplier of the number of foes of a room
 * @loot: multiplier of the gold and of the rolls of the rewards
 *
 * What a level and a group size make of a piece of content.  Filled by
 * lf_group_scale_compute().
 */
typedef struct {
	guint    party_size;
	gdouble  health;
	gdouble  damage;
	gdouble  foes;
	gdouble  loot;
} LfGroupScale;

/**
 * lf_group_scale_compute:
 * @party_size: the players (0 counts as 1, more than
 *   %LF_GROUP_SCALE_MAX_PARTY as that)
 * @level: the content's level (the player's or the group's average,
 *   1 ..)
 * @out_scale: (out caller-allocates): the scale
 *
 * The level part is the Oblivion gates' (4 % health a level past the
 * first, 3 % damage every 2 levels, lf_gates_scale()); each player past
 * the first adds to health 60 % up to the fifth player and 45 % after,
 * to damage 10 % and 6 %, to the number of foes 35 % and 20 %, to the
 * loot 25 % and 15 %.  A party of one is the content as designed.
 */
void
lf_group_scale_compute(
	guint          party_size,
	gint           level,
	LfGroupScale  *out_scale
);

/**
 * lf_group_scale_foe_count:
 * @base: the foes a room has as designed
 * @scale: a scale
 *
 * Returns: the foes the room holds for that scale (@base for a party of
 *   one, rounded to the nearest, never below @base, at most 256)
 */
guint
lf_group_scale_foe_count(
	guint                base,
	const LfGroupScale  *scale
);

/**
 * lf_group_scale_tier_bonus:
 * @party_size: the players
 *
 * Returns: how many gear tiers a full clear's guaranteed piece is
 *   raised by for the group: 0 below five players, 1 from five, 2 from
 *   ten
 */
guint
lf_group_scale_tier_bonus(guint party_size);

G_END_DECLS

#endif /* LF_GROUP_SCALE_H */
