/*
 * lf-server-pvp-private.h - how the server makes and asks its PvP
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M19 unit U19.2.  Not installed, not scanned.  The shared world asks
 * these when a player strikes, heals, rests, travels or stands again;
 * the server when a player enters a room.
 */

#ifndef LF_SERVER_PVP_PRIVATE_H
#define LF_SERVER_PVP_PRIVATE_H

#include "librefall.h"

G_BEGIN_DECLS

/* the PvP of @server (borrowed: the server owns it); reads the "pvp"
 * record (the season, the match counter, the history) */
LfServerPvp *
lf_server_pvp_new(
	LfServer  *server,
	GError   **error
);

/* the "pvp" message; FALSE for every other opcode */
gboolean
lf_server_pvp_handle(
	LfServerPvp *self,
	const gchar *account,
	guint        opcode,
	GVariant    *payload
);

/* one fixed tick of @step seconds (after the world) */
void
lf_server_pvp_tick(
	LfServerPvp *self,
	gdouble      step
);

/* writes the "pvp" record */
gboolean
lf_server_pvp_save(
	LfServerPvp  *self,
	GError      **error
);

/* whether @account may enter the room @key (a match room: only its
 * players); FALSE with the reason in @why */
gboolean
lf_server_pvp_may_enter(
	LfServerPvp  *self,
	const gchar  *account,
	const gchar  *key,
	const gchar **why
);

/* a player entered a room (after the server moved it there) */
void
lf_server_pvp_entered(
	LfServerPvp *self,
	const gchar *account,
	const gchar *key
);

/*
 * lf_server_pvp_attack:
 * The world action "attack" on @entity when it is a player's body or a
 * match's object (a siege gate): TRUE when PvP took the blow (struck or
 * refused), FALSE when @entity is none of these (the world's foes).
 */
gboolean
lf_server_pvp_attack(
	LfServerPvp *self,
	const gchar *account,
	guint64      entity
);

/* whether @account fights another player now (no rest, no journey) */
gboolean
lf_server_pvp_in_fight(
	LfServerPvp *self,
	const gchar *account
);

/* whether @account may heal @patient (never an enemy of a duel or match) */
gboolean
lf_server_pvp_may_help(
	LfServerPvp *self,
	const gchar *account,
	const gchar *patient
);

/* @account healed @amount points (the scoreboard) */
void
lf_server_pvp_note_heal(
	LfServerPvp *self,
	const gchar *account,
	guint        amount
);

/* where a fallen player of a match stands again; TRUE with @position
 * and whether at full health */
gboolean
lf_server_pvp_get_respawn(
	LfServerPvp *self,
	const gchar *account,
	gdouble     *position,
	gboolean    *full
);

/* the gaps unit G5 (tests): the fixed map points moved onto the hall's
 * floor or refused since the server started */
guint
lf_server_pvp_get_points_checked(LfServerPvp *self);

/* the gaps unit G5 (tests): the place of objective @index of the match
 * @account fights in; FALSE when none */
gboolean
lf_server_pvp_get_match_point(
	LfServerPvp *self,
	const gchar *account,
	guint        index,
	gdouble     *out
);

/* the gaps unit G5 (tests): the match bots' sidesteps against players,
 * their backing off (*@out_kites) and their ways round a shut gate
 * (*@out_detours) since the server started */
guint
lf_server_pvp_get_bot_moves(
	LfServerPvp *self,
	guint       *out_kites,
	guint       *out_detours
);

G_END_DECLS

#endif /* LF_SERVER_PVP_PRIVATE_H */
