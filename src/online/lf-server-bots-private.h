/*
 * lf-server-bots-private.h - how the server makes and runs its bots
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M17 unit U17.3.  Not installed, not scanned.
 */

#ifndef LF_SERVER_BOTS_PRIVATE_H
#define LF_SERVER_BOTS_PRIVATE_H

#include "librefall.h"

G_BEGIN_DECLS

/*
 * lf_server_bots_new:
 * The bots of @server (borrowed: the server owns them).  They follow
 * the server's "player-left" and "bot-message" signals and the world's
 * "event-due", "foe-died" and "player-died".
 */
LfServerBots *
lf_server_bots_new(LfServer *server);

/* one realm tick: mirror the rooms with bots, the parties, the brains */
void
lf_server_bots_tick(
	LfServerBots *self,
	gdouble       step
);

/* a player's message about bots (world action "bots"), or a group
 * invitation that a full party with bots makes room for; FALSE: not
 * the bots' business (the world and the groups take it) */
gboolean
lf_server_bots_handle(
	LfServerBots *self,
	const gchar  *account,
	guint         opcode,
	GVariant     *payload
);

/* what the actors of a room sense (transfer container) */
GPtrArray *
lf_server_bots_list_bodies(
	LfServerBots *self,
	const gchar  *room
);

/* the room's piles (LfBotPile*, the array holds references) */
GPtrArray *
lf_server_bots_list_piles(
	LfServerBots *self,
	const gchar  *room
);

/* the mirror learns what a bot's own request changed: a foe (its
 * health, life, target), the room's piles (read again when asked) */
void
lf_server_bots_refresh_foe(
	LfServerBots *self,
	const gchar  *room,
	guint64       entity
);

void
lf_server_bots_forget_piles(
	LfServerBots *self,
	const gchar  *room
);

/* a bot said a line */
void
lf_server_bots_say(
	LfServerBots *self,
	const gchar  *account,
	const gchar  *name,
	const gchar  *line
);

/* an actor asked the world for something (the stats) */
void
lf_server_bots_count_request(LfServerBots *self);

/*
 * U19.1: a bot of @role for the group finder's instance @room: it joins
 * @leader's group (a raid too), stands at the room's start and never
 * leaves the instance to follow anybody.  Returns its account (free it),
 * or NULL with @error (no bots, the realm's limit, a full group).
 */
gchar *
lf_server_bots_join_instance(
	LfServerBots  *self,
	const gchar   *leader,
	LfBotRole      role,
	const gchar   *room,
	guint          level,
	GError       **error
);

/* the finder instance's room a bot belongs to, NULL */
const gchar *
lf_server_bots_get_instance(
	LfServerBots *self,
	const gchar  *account
);

/*
 * lf_server_bots_set_allies:
 * The gaps unit G5: the players the party led by the bot @leader looks
 * after beside its own members (a PvP side's players): they join the
 * party the brains see (its healer heals them, its focus may be theirs).
 * NULL or an empty list clears it; the list goes with the leader.
 */
void
lf_server_bots_set_allies(
	LfServerBots        *self,
	const gchar         *leader,
	const gchar * const *accounts
);

G_END_DECLS

#endif /* LF_SERVER_BOTS_PRIVATE_H */
