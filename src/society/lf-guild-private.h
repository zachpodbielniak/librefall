/*
 * lf-guild-private.h - LfGuild internals for LfGuildManager (U6.2)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Not installed and not introspected.  The manager owns the guilds and
 * sets what the guild cannot know itself: the membership, the rank
 * titles read from FALL.EXE, the knightly order's region and flags.
 */

#ifndef LF_GUILD_PRIVATE_H
#define LF_GUILD_PRIVATE_H

#include "librefall.h"

G_BEGIN_DECLS

/* KnightlyOrder flags: the house, then one armor bit per rank from bit 2 */
#define LF_GUILD_FLAG_ARMOR_LEGACY (1)
#define LF_GUILD_FLAG_HOUSE        (2)
#define LF_GUILD_FLAG_ARMOR_START  (4)

/* the player's membership: @rank -1 ends it */
G_GNUC_INTERNAL void
lf_guild_set_membership(
	LfGuild *self,
	gint     rank,
	guint32  last_rank_change
);

/* the titles of ranks 0 .. LF_GUILD_RANK_COUNT - 1 (copied); NULL clears */
G_GNUC_INTERNAL void
lf_guild_set_titles(
	LfGuild             *self,
	const gchar * const *titles
);

/* the knightly order's region (FACTION.TXT), -1 none */
G_GNUC_INTERNAL void
lf_guild_set_region(
	LfGuild *self,
	gint     region
);

G_GNUC_INTERNAL gint
lf_guild_get_flags(LfGuild *self);

G_GNUC_INTERNAL void
lf_guild_set_flags(
	LfGuild *self,
	gint     flags
);

/* the TEXT.RSC record of a guild message ("eligible", "welcome", ...), 0 none */
G_GNUC_INTERNAL guint
lf_guild_get_text_id(
	LfGuild     *self,
	const gchar *key
);

/* Guild.TokensPromotion: the record announcing @rank, 0 none */
G_GNUC_INTERNAL guint
lf_guild_get_promotion_text(
	LfGuild *self,
	gint     rank
);

/* the FALL.EXE pool ordinal of the temple deity's description, -1 none */
G_GNUC_INTERNAL gint
lf_guild_get_deity_description(LfGuild *self);

/* the Thieves Guild and the Dark Brotherhood never expel */
G_GNUC_INTERNAL gboolean
lf_guild_never_expels(LfGuild *self);

G_END_DECLS

#endif /* LF_GUILD_PRIVATE_H */
