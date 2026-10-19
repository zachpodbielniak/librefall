/*
 * lf-server-bots.h - the realm's bots: U17.2's brains on the server
 * (M17, U17.3)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M17 unit U17.3.  #LfServerBots is owned by the #LfServer
 * (lf_server_get_bots()) and runs on its thread after the shared world
 * at every realm tick (lf-server-world.h).  With the server key
 * bots-enabled it plays bots: players without a connection
 * (lf_server_add_bot(): a local seat of the realm, a replicated body, a
 * guest's realm character), each driven by an #LfBot brain through an
 * #LfServerActor on its mirrored #LfServerBody, in an #LfServerBotParty
 * made of its server group:
 *
 * - fill-ins: a player asks for bots (the slash command /bots, the
 *   world action %LF_WORLD_ACTION_BOTS); they join the player's group
 *   (the group's own invite and accept), take the player's level, follow
 *   the leader into every room and fight with the party;
 * - crews: every room of bots-rooms (dungeons, empty places of the
 *   realm) gets a group of bots-per-room bots while too few players are
 *   there; a dungeon crew hunts the room's foes.  The checks run on the
 *   realm clock (lf_server_world_schedule(), event "bots-fill");
 * - bots leave when people come: a crew shrinks as players enter its
 *   room, a full party drops a bot for the player its leader invites,
 *   and a full realm gives a bot's seat to a player who logs in.
 *
 * Nothing of a bot is stored.  See docs/online/bots.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_SERVER_BOTS_H
#define LF_SERVER_BOTS_H

#include <glib-object.h>

#include "lf-types.h"
#include "bots/lf-bot.h"
#include "online/lf-server-actor.h"

G_BEGIN_DECLS

/**
 * LF_SERVER_BOTS_FILL_EVENT:
 * The realm event (lf_server_world_schedule()) on which the crews of
 * bots-rooms are brought back.
 */
#define LF_SERVER_BOTS_FILL_EVENT "bots-fill"

/**
 * LfServerBotsStats:
 * @bots: bots playing
 * @mirrored_rooms: rooms mirrored for the bots
 * @ticks: realm ticks the bots ran
 * @thinks: decisions made
 * @requests: world actions the bots asked for
 * @refusals: world actions refused
 * @kills: foes the bots killed (their killing blows)
 * @deaths: bot deaths
 * @joined: bots that logged in since the start
 * @left: bots that logged out since the start
 * @tick_us_last: microseconds of the last tick's bot work
 * @tick_us_max: the longest tick's bot work
 * @tick_us_total: all the ticks' bot work
 *
 * The bots' share of the realm (the load test reads it).
 */
typedef struct {
	guint   bots;
	guint   mirrored_rooms;
	guint64 ticks;
	guint64 thinks;
	guint64 requests;
	guint64 refusals;
	guint64 kills;
	guint64 deaths;
	guint64 joined;
	guint64 left;
	gint64  tick_us_last;
	gint64  tick_us_max;
	gint64  tick_us_total;
} LfServerBotsStats;

#define LF_TYPE_SERVER_BOTS (lf_server_bots_get_type())

G_DECLARE_FINAL_TYPE(LfServerBots, lf_server_bots, LF, SERVER_BOTS, GObject)

/**
 * lf_server_get_bots:
 * @self: an #LfServer
 *
 * Returns: (transfer none): the realm's bots
 */
LfServerBots *
lf_server_get_bots(LfServer *self);

/**
 * lf_server_bots_get_count:
 * @self: an #LfServerBots
 *
 * Returns: the bots playing
 */
guint
lf_server_bots_get_count(LfServerBots *self);

/**
 * lf_server_bots_list:
 * @self: an #LfServerBots
 *
 * Returns: (transfer full) (element-type utf8): the accounts of the
 *   bots playing, in the order they came
 */
GPtrArray *
lf_server_bots_list(LfServerBots *self);

/**
 * lf_server_bots_get_bot:
 * @self: an #LfServerBots
 * @account: a bot's account
 *
 * Returns: (transfer none) (nullable): its brain
 */
LfBot *
lf_server_bots_get_bot(
	LfServerBots *self,
	const gchar  *account
);

/**
 * lf_server_bots_get_actor:
 * @self: an #LfServerBots
 * @account: a bot's account
 *
 * Returns: (transfer none) (nullable): its actor
 */
LfServerActor *
lf_server_bots_get_actor(
	LfServerBots *self,
	const gchar  *account
);

/**
 * lf_server_bots_get_owner:
 * @self: an #LfServerBots
 * @account: a bot's account
 *
 * Returns: (transfer none) (nullable): the player a fill-in plays for,
 *   %NULL for a crew's bot
 */
const gchar *
lf_server_bots_get_owner(
	LfServerBots *self,
	const gchar  *account
);

/**
 * lf_server_bots_get_crew_room:
 * @self: an #LfServerBots
 * @account: a bot's account
 *
 * Returns: (transfer none) (nullable): the room a crew's bot fills,
 *   %NULL for a fill-in
 */
const gchar *
lf_server_bots_get_crew_room(
	LfServerBots *self,
	const gchar  *account
);

/**
 * lf_server_bots_fill_party:
 * @self: an #LfServerBots
 * @account: the playing player who asks (alone, or the group's leader)
 * @count: how many bots (1 .. %LF_PARTY_MAX_MEMBERS)
 * @roles: (nullable): roles, space-separated ("tank healer"), in order;
 *   %NULL or missing ones: what the party lacks (a tank, a healer, then
 *   damage)
 * @error: return location for a #GError
 *
 * Bots join @account's group (made when @account has none) at
 * @account's level, beside @account, and follow the group's leader.
 * Never more than bots-party-size members or bots-max bots.
 *
 * Returns: (transfer full) (array zero-terminated=1): the accounts of
 *   the bots that joined, or %NULL with %LF_ERROR_NOT_ALLOWED (bots off,
 *   not the leader, the party or the realm full, not in a room) or
 *   %LF_ERROR_INVALID_DATA (an unknown role)
 */
gchar **
lf_server_bots_fill_party(
	LfServerBots  *self,
	const gchar   *account,
	guint          count,
	const gchar   *roles,
	GError       **error
);

/**
 * lf_server_bots_spawn:
 * @self: an #LfServerBots
 * @role: the bot's #LfBotRole
 * @room: the room it stands in
 * @at: (array fixed-size=3): where, in the room's frame
 * @level: its level (1 .. 100)
 * @error: return location for a #GError
 *
 * A bot of its own, for a caller that steers it (U19.2: a match's bots,
 * placed and commanded by #LfServerPvp): no player, no crew and no
 * group, so the balance leaves it alone; lf_server_bots_remove() ends
 * it.
 *
 * Returns: (transfer full) (nullable): its account, %NULL with
 *   %LF_ERROR_NOT_ALLOWED (bots off, bots-max reached, the room full)
 */
gchar *
lf_server_bots_spawn(
	LfServerBots   *self,
	LfBotRole       role,
	const gchar    *room,
	const gdouble  *at,
	guint           level,
	GError        **error
);

/**
 * lf_server_bots_form_group:
 * @self: an #LfServerBots
 * @accounts: (array zero-terminated=1): two or more bots' accounts
 *
 * The bots form one group under the first (the group's own invite and
 * accept), so their brains share a party: a healer heals the others,
 * all strike the leader's foe (U19.2: a match side's bots).
 *
 * Returns: %TRUE when every bot joined
 */
gboolean
lf_server_bots_form_group(
	LfServerBots        *self,
	const gchar * const *accounts
);

/**
 * lf_server_bots_dismiss:
 * @self: an #LfServerBots
 * @account: a player
 *
 * The fill-ins @account asked for (and, for a leader, every bot of the
 * group) leave.
 *
 * Returns: the bots that left
 */
guint
lf_server_bots_dismiss(
	LfServerBots *self,
	const gchar  *account
);

/**
 * lf_server_bots_remove:
 * @self: an #LfServerBots
 * @account: a bot's account
 *
 * The bot leaves its group and the realm.
 *
 * Returns: %TRUE when it played
 */
gboolean
lf_server_bots_remove(
	LfServerBots *self,
	const gchar  *account
);

/**
 * lf_server_bots_fill_rooms:
 * @self: an #LfServerBots
 *
 * The crew check (also run on the realm event
 * %LF_SERVER_BOTS_FILL_EVENT): every room of bots-rooms with fewer than
 * bots-per-room bots and players gets bots up to it.
 *
 * Returns: the bots that came
 */
guint
lf_server_bots_fill_rooms(LfServerBots *self);

/**
 * lf_server_bots_make_room:
 * @self: an #LfServerBots
 *
 * One bot gives up its seat (a crew's first, then a fill-in): the
 * server asks this when a player logs in to a full realm.
 *
 * Returns: %TRUE when a bot left
 */
gboolean
lf_server_bots_make_room(LfServerBots *self);

/**
 * lf_server_bots_clear:
 * @self: an #LfServerBots
 *
 * Every bot leaves (the server stops).
 */
void
lf_server_bots_clear(LfServerBots *self);

/**
 * lf_server_bots_advance:
 * @self: an #LfServerBots
 * @seconds: real seconds
 *
 * Runs the shared world and the bots as if @seconds of real time
 * passed, in the realm's 50 ms ticks, without the network (tests and
 * the load test; the server ticks them itself).
 */
void
lf_server_bots_advance(
	LfServerBots *self,
	gdouble       seconds
);

/**
 * lf_server_bots_get_stats:
 * @self: an #LfServerBots
 * @out_stats: (out caller-allocates): the counters
 */
void
lf_server_bots_get_stats(
	LfServerBots      *self,
	LfServerBotsStats *out_stats
);

/**
 * lf_server_bots_check_mirror:
 * @self: an #LfServerBots
 * @error: return location for a #GError
 *
 * Compares every mirrored body with the server's own state (positions,
 * health, life, the foes' targets): the bots act on what the server
 * holds, never on a stale copy.
 *
 * Returns: %TRUE when they agree; %FALSE with %LF_ERROR_INVALID_DATA
 *   naming the first difference
 */
gboolean
lf_server_bots_check_mirror(
	LfServerBots  *self,
	GError       **error
);

/**
 * LfServerBots::chat:
 * @bots: the #LfServerBots
 * @account: the bot
 * @name: its name
 * @line: what it says
 *
 * A bot said a line (its brain's chat; the realm's chat channel is U16.2's).
 */

/**
 * LfServerBots::joined:
 * @bots: the #LfServerBots
 * @account: the bot
 *
 * A bot logged in.
 */

/**
 * LfServerBots::left:
 * @bots: the #LfServerBots
 * @account: the bot
 * @reason: why ("dismissed", "yielded", "owner-left", ...)
 *
 * A bot logged out.
 */

G_END_DECLS

#endif /* LF_SERVER_BOTS_H */
