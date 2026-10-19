/*
 * lf-server-pvp.h - player against player on the realm: duels, the wild
 * zone, arenas, battlegrounds, matchmaking, rated seasons
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M19 unit U19.2.  #LfServerPvp is owned by the #LfServer
 * (lf_server_get_pvp()) and runs on its thread after the shared world
 * at every realm tick.  It decides who may fight whom and keeps every
 * fight's score; the blows themselves are the shared world's (the world
 * action "attack" on a player's body, lf-server-world.h):
 *
 * - duels: a challenge, the other's consent, a countdown, a fight to
 *   the last point of health (never a death), a time limit;
 * - the wild zone: the rooms of pvp-wild-zones where players outside
 *   each other's group fight freely (protection after entering and
 *   respawning, honour for kills, never twice for the same victim in a
 *   while);
 * - queues on libregnum's #LrgMmoMatchmaker for the arenas (2v2, 3v3,
 *   5v5, rated in seasons on #LrgMmoSeason) and the battlegrounds
 *   (capture the flag, resource control, the Iliac Bay siege), parties
 *   whole, bots filling a queue that waited too long;
 * - matches in their own rooms ("interior:custom:pvp:MAP:ID"), only the
 *   match's players may enter, with leavers, disconnects (a grace to
 *   come back), deserters, ties, the scoreboard, honour and ratings;
 * - seasons that end and begin on the realm's own time, their
 *   champions' titles and rewards, kept across restarts (the "pvp"
 *   record and the season's records in the store).
 *
 * Everything is off until the server key pvp-enabled is set.  See
 * docs/online/pvp.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_SERVER_PVP_H
#define LF_SERVER_PVP_H

#include <glib-object.h>

#include "lf-types.h"
#include "online/lf-online-pvp.h"

G_BEGIN_DECLS

#define LF_TYPE_SERVER_PVP (lf_server_pvp_get_type())
G_DECLARE_FINAL_TYPE(LfServerPvp, lf_server_pvp, LF, SERVER_PVP, GObject)

/**
 * lf_server_get_pvp:
 * @self: an #LfServer
 *
 * Returns: (transfer none): the server's PvP
 */
LfServerPvp *
lf_server_get_pvp(LfServer *self);

/**
 * lf_server_pvp_is_enabled:
 * @self: an #LfServerPvp
 *
 * Returns: whether the realm has PvP (pvp-enabled)
 */
gboolean
lf_server_pvp_is_enabled(LfServerPvp *self);

/**
 * lf_server_pvp_is_wild:
 * @self: an #LfServerPvp
 * @room: (nullable): a room key
 *
 * Returns: whether @room is in the wild zone (pvp-wild-zones)
 */
gboolean
lf_server_pvp_is_wild(
	LfServerPvp *self,
	const gchar *room
);

/**
 * lf_server_pvp_are_enemies:
 * @self: an #LfServerPvp
 * @account: a playing account
 * @other: another playing account
 *
 * Whether @account may strike @other now: the two fight a duel, are on
 * different sides of a running match, or meet in the wild zone outside
 * each other's group, alive and unprotected (the realm's bots ask it to
 * tell enemy players).
 *
 * Returns: %TRUE when they are enemies
 */
gboolean
lf_server_pvp_are_enemies(
	LfServerPvp *self,
	const gchar *account,
	const gchar *other
);

/**
 * lf_server_pvp_get_match_count:
 * @self: an #LfServerPvp
 *
 * Returns: the matches being played or shown
 */
guint
lf_server_pvp_get_match_count(LfServerPvp *self);

/**
 * lf_server_pvp_get_match_room:
 * @self: an #LfServerPvp
 * @account: an account
 *
 * Returns: (nullable): the room of @account's match
 */
const gchar *
lf_server_pvp_get_match_room(
	LfServerPvp *self,
	const gchar *account
);

/**
 * lf_server_pvp_get_match_phase:
 * @self: an #LfServerPvp
 * @account: an account
 *
 * Returns: the phase of @account's match (%LF_PVP_PHASE_NONE without
 *   one)
 */
LfPvpPhase
lf_server_pvp_get_match_phase(
	LfServerPvp *self,
	const gchar *account
);

/**
 * lf_server_pvp_get_match_team:
 * @self: an #LfServerPvp
 * @account: an account in a match
 *
 * Returns: its side (0 or 1), -1 without a match
 */
gint
lf_server_pvp_get_match_team(
	LfServerPvp *self,
	const gchar *account
);

/**
 * lf_server_pvp_list_match:
 * @self: an #LfServerPvp
 * @account: an account in a match
 * @team: a side (0 or 1)
 *
 * Returns: (transfer full) (array zero-terminated=1) (nullable): the
 *   accounts on that side of @account's match, %NULL without one
 */
gchar **
lf_server_pvp_list_match(
	LfServerPvp *self,
	const gchar *account,
	guint        team
);

/**
 * lf_server_pvp_get_scoreboard:
 * @self: an #LfServerPvp
 * @account: an account in a match
 *
 * Returns: (transfer full) (nullable): the scoreboard of its match
 *   (%LF_PVP_SCOREBOARD_TYPE)
 */
GVariant *
lf_server_pvp_get_scoreboard(
	LfServerPvp *self,
	const gchar *account
);

/**
 * lf_server_pvp_get_queue_mode:
 * @self: an #LfServerPvp
 * @account: an account
 *
 * Returns: (nullable): the mode @account waits for
 */
const gchar *
lf_server_pvp_get_queue_mode(
	LfServerPvp *self,
	const gchar *account
);

/**
 * lf_server_pvp_get_duel_opponent:
 * @self: an #LfServerPvp
 * @account: an account
 * @out_phase: (out) (optional): the #LfPvpDuelPhase
 *
 * Returns: (nullable): the other player of @account's duel or challenge
 */
const gchar *
lf_server_pvp_get_duel_opponent(
	LfServerPvp    *self,
	const gchar    *account,
	LfPvpDuelPhase *out_phase
);

/**
 * lf_server_pvp_get_season:
 * @self: an #LfServerPvp
 * @out_ends: (out) (optional): when the season ends (Unix s)
 *
 * Returns: the current season's number (from 1)
 */
guint
lf_server_pvp_get_season(
	LfServerPvp *self,
	gint64      *out_ends
);

/**
 * lf_server_pvp_get_rating:
 * @self: an #LfServerPvp
 * @account: an account
 * @mode: an arena #LfPvpMode
 * @out_games: (out) (optional): its rated games this season
 * @error: return location for a #GError
 *
 * Returns: @account's rating in @mode's bracket this season (the base
 *   rating before its first game), 0 with @error
 */
guint
lf_server_pvp_get_rating(
	LfServerPvp  *self,
	const gchar  *account,
	LfPvpMode     mode,
	guint        *out_games,
	GError      **error
);

/**
 * lf_server_pvp_end_season:
 * @self: an #LfServerPvp
 * @error: return location for a #GError
 *
 * Ends the season now and begins the next (an administrator's command,
 * and what the tick does when the season's end passed): the brackets'
 * champions get their titles, every rated player the season's honour,
 * the history keeps the season, and the new season's ratings start at
 * the base rating.
 *
 * Returns: %TRUE when the next season began
 */
gboolean
lf_server_pvp_end_season(
	LfServerPvp  *self,
	GError      **error
);

/**
 * lf_server_pvp_get_history:
 * @self: an #LfServerPvp
 *
 * Returns: (transfer full): the ended seasons, "aa{sv}" (number u,
 *   started x, ended x, champions a(ssu): bracket, account, rating)
 */
GVariant *
lf_server_pvp_get_history(LfServerPvp *self);

/**
 * LfServerPvp::match-started:
 * @pvp: the #LfServerPvp
 * @match: the match id
 * @mode: the #LfPvpMode nick
 * @room: the match's room key
 *
 * Emitted when a match was made (its players are told where to go).
 */

/**
 * LfServerPvp::match-ended:
 * @pvp: the #LfServerPvp
 * @match: the match id
 * @mode: the #LfPvpMode nick
 * @winner: the winning side + 1, 0 for a draw
 *
 * Emitted when a match was decided.
 */

/**
 * LfServerPvp::duel-ended:
 * @pvp: the #LfServerPvp
 * @first: the challenger's account
 * @second: the challenged player's account
 * @winner: (nullable): the winner's account, %NULL for a draw
 * @why: "yielded", "forfeit", "fled", "left", "time"
 *
 * Emitted when a duel was decided.
 */

G_END_DECLS

#endif /* LF_SERVER_PVP_H */
