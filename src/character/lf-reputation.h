/*
 * lf-reputation.h - the reputation window's model
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M8 unit U8.5.  Rows of the player's standing with the factions of
 * FACTION.TXT (#LfFactionTable) and the guilds, temples, orders and
 * covens (#LfGuildManager): the reputation as a word and a bar, the
 * rank and its title, and what the next rank needs and brings.  See
 * docs/ui/character-windows.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_REPUTATION_H
#define LF_REPUTATION_H

#include <glib-object.h>

#include "lf-types.h"
#include "lf-enums.h"

G_BEGIN_DECLS

#define LF_TYPE_REPUTATION_ROW (lf_reputation_row_get_type())

/**
 * LfReputationRow:
 * @faction: the faction id
 * @name: its name
 * @guild: it is a guild's, temple's, order's or coven's own faction
 * @guild_kind: the kind of guild, %LF_GUILD_KIND_NONE for other factions
 * @reputation: the player's reputation with it (-100 .. 100)
 * @standing: the reputation as a word ("Neutral", "Liked", ...)
 * @bar: the reputation on a bar, 0.0 (-100) .. 1.0 (100)
 * @member: the player belongs to the guild
 * @rank: the player's rank, -1 outside
 * @rank_title: (nullable): the rank's title
 * @next_rank: the rank the player may reach next (0 to join), -1 none
 * @next_title: (nullable): its title
 * @next_reputation: the reputation it needs, 0 without a next rank
 * @next_ready: the player qualifies for it now (the guild's monthly
 *   check, or joining, still has to happen)
 * @next_text: (nullable): what the next rank needs and brings
 *
 * One row of the reputation window.  A boxed type.
 */
typedef struct {
	gint         faction;
	gchar       *name;
	gboolean     guild;
	LfGuildKind  guild_kind;
	gint         reputation;
	gchar       *standing;
	gdouble      bar;
	gboolean     member;
	gint         rank;
	gchar       *rank_title;
	gint         next_rank;
	gchar       *next_title;
	gint         next_reputation;
	gboolean     next_ready;
	gchar       *next_text;
} LfReputationRow;

GType
lf_reputation_row_get_type(void) G_GNUC_CONST;

/**
 * lf_reputation_row_copy:
 * @row: a row
 *
 * Returns: (transfer full): a copy
 */
LfReputationRow *
lf_reputation_row_copy(const LfReputationRow *row);

/**
 * lf_reputation_row_free:
 * @row: (nullable): a row
 */
void
lf_reputation_row_free(LfReputationRow *row);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfReputationRow, lf_reputation_row_free)

/**
 * lf_reputation_standing:
 * @reputation: a reputation (-100 .. 100)
 *
 * Returns: (transfer none): the word for it: "Hated" (below -50),
 *   "Hostile" (-50 .. -21), "Disliked" (-20 .. -1), "Neutral" (0 .. 9),
 *   "Liked" (10 .. 29), "Honored" (30 .. 59), "Revered" (60 and above)
 */
const gchar *
lf_reputation_standing(gint reputation);

/**
 * lf_reputation_row_new:
 * @session: the session (its factions, guilds and player)
 * @faction: a faction id
 *
 * Returns: (transfer full) (nullable): the faction's row, %NULL for an
 *   unknown faction or a session without factions
 */
LfReputationRow *
lf_reputation_row_new(
	LfSession *session,
	gint       faction
);

/**
 * lf_reputation_collect:
 * @session: the session
 * @filter: which rows
 *
 * The rows of @filter: the guilds first (members before the rest),
 * then the other factions, each part by name.
 *
 * Returns: (transfer container) (element-type LfReputationRow): the rows
 */
GPtrArray *
lf_reputation_collect(
	LfSession          *session,
	LfReputationFilter  filter
);

G_END_DECLS

#endif /* LF_REPUTATION_H */
