/*
 * lf-arena-league.h - the offline arena league of the big cities
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M13 unit U13.9.  One ladder of champions (data/tables/arena-league.yaml)
 * that the arena master of every city keeps: rank 1 is the best, the
 * player starts below the last rank and climbs by beating the champion
 * one rank up.  A champion is a plain enemy (the table's mobile id for
 * its rank) scaled to the player's level and its height on the ladder.
 * A win takes the rank (the beaten champion steps down one) and pays the
 * rank's purse; a loss or a forfeit costs the entry fee.  The ladder is
 * a pure function of the world seed until fights change it; the fights
 * themselves (spawning, the win) are #LfActivities'.  See
 * docs/activities/arena.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_ARENA_LEAGUE_H
#define LF_ARENA_LEAGUE_H

#include <glib-object.h>

#include "lf-types.h"

G_BEGIN_DECLS

/**
 * LfArenaChampion:
 * @rank: the champion's rank, 1 the best
 * @name: the champion's name (invented)
 * @mobile_id: the enemy the champion fights as
 * @wins: fights the champion won against the player
 *
 * One rung of the ladder.  Borrowed from the league.
 */
typedef struct {
	guint  rank;
	gchar *name;
	gint   mobile_id;
	guint  wins;
} LfArenaChampion;

#define LF_TYPE_ARENA_LEAGUE (lf_arena_league_get_type())

G_DECLARE_FINAL_TYPE(LfArenaLeague, lf_arena_league, LF, ARENA_LEAGUE, GObject)

/**
 * LfArenaLeague:
 *
 * The ladder and the player's place on it.
 */

/**
 * lf_arena_league_new:
 * @seed: the world seed (the champions' names)
 *
 * Returns: (transfer full): a fresh ladder, the player unranked
 */
LfArenaLeague *
lf_arena_league_new(guint64 seed);

/**
 * lf_arena_league_reset:
 * @self: an #LfArenaLeague
 * @seed: the world seed
 *
 * Draws the ladder again (a new game).
 */
void
lf_arena_league_reset(
	LfArenaLeague *self,
	guint64        seed
);

/**
 * lf_arena_league_get_ranks:
 * @self: an #LfArenaLeague
 *
 * Returns: ranks on the ladder (the table's `ranks`)
 */
guint
lf_arena_league_get_ranks(LfArenaLeague *self);

/**
 * lf_arena_league_get_champion:
 * @self: an #LfArenaLeague
 * @rank: 1 .. lf_arena_league_get_ranks()
 *
 * Returns: (transfer none) (nullable): who holds @rank (%NULL for the
 *   player's own rank or one out of range)
 */
const LfArenaChampion *
lf_arena_league_get_champion(
	LfArenaLeague *self,
	guint          rank
);

/**
 * lf_arena_league_get_player_rank:
 * @self: an #LfArenaLeague
 *
 * Returns: the player's rank; lf_arena_league_get_ranks() + 1 while
 *   unranked
 */
guint
lf_arena_league_get_player_rank(LfArenaLeague *self);

/**
 * lf_arena_league_get_opponent:
 * @self: an #LfArenaLeague
 *
 * Returns: (transfer none) (nullable): the champion one rank above the
 *   player, %NULL once the player holds rank 1
 */
const LfArenaChampion *
lf_arena_league_get_opponent(LfArenaLeague *self);

/**
 * lf_arena_league_opponent_level:
 * @self: an #LfArenaLeague
 * @player_level: the player's level
 *
 * The level the next opponent fights at: the player's level plus
 * `level-bonus` x (ranks - opponent rank + 1) / ranks.
 *
 * Returns: the level, 0 without an opponent
 */
gint
lf_arena_league_opponent_level(
	LfArenaLeague *self,
	gint           player_level
);

/**
 * lf_arena_league_health_percent:
 * @opponent_level: the opponent's level
 * @enemy_level: the enemy's own level
 *
 * Returns: the opponent's health in percent of the enemy's: 100 plus
 *   `health-per-level` for every level over the enemy's
 */
gint
lf_arena_league_health_percent(
	gint opponent_level,
	gint enemy_level
);

/**
 * lf_arena_league_get_purse:
 * @self: an #LfArenaLeague
 * @rank: a rank
 *
 * Returns: the purse a win for @rank pays
 */
gint
lf_arena_league_get_purse(
	LfArenaLeague *self,
	guint          rank
);

/**
 * lf_arena_league_get_entry_fee:
 *
 * Returns: the gold a challenge costs (the table's `entry-fee`)
 */
gint
lf_arena_league_get_entry_fee(void);

/**
 * lf_arena_league_record_win:
 * @self: an #LfArenaLeague
 *
 * The player beat the opponent: the player takes its rank and every
 * champion from there down to the player's old rank steps down one.
 *
 * Returns: the purse won, 0 without an opponent
 */
gint
lf_arena_league_record_win(LfArenaLeague *self);

/**
 * lf_arena_league_record_loss:
 * @self: an #LfArenaLeague
 *
 * The opponent won (or the player forfeited): its wins count up.
 */
void
lf_arena_league_record_loss(LfArenaLeague *self);

/**
 * lf_arena_league_get_record:
 * @self: an #LfArenaLeague
 * @out_wins: (out) (optional): the player's wins
 * @out_losses: (out) (optional): the player's losses
 */
void
lf_arena_league_get_record(
	LfArenaLeague *self,
	guint         *out_wins,
	guint         *out_losses
);

/**
 * lf_arena_league_save_state:
 * @self: an #LfArenaLeague
 *
 * Returns: (transfer full): `a{sv}`: "rank", "wins", "losses",
 *   "champions" (`a(sii)`: name, mobile id, wins, best rank first)
 */
GVariant *
lf_arena_league_save_state(LfArenaLeague *self);

/**
 * lf_arena_league_restore_state:
 * @self: an #LfArenaLeague
 * @state: lf_arena_league_save_state() output
 * @error: return location for a #GError
 *
 * Returns: %TRUE on success; on %LF_ERROR_INVALID_DATA nothing changes
 */
gboolean
lf_arena_league_restore_state(
	LfArenaLeague  *self,
	GVariant       *state,
	GError        **error
);

G_END_DECLS

#endif /* LF_ARENA_LEAGUE_H */
