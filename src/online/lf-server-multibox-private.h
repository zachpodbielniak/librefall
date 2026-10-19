/*
 * lf-server-multibox-private.h - the server's side of multiboxing
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M16 unit U16.4.  The server relays what each player targets to the
 * other members of its group, for their /assist.  Not installed, not
 * scanned.
 */

#ifndef LF_SERVER_MULTIBOX_PRIVATE_H
#define LF_SERVER_MULTIBOX_PRIVATE_H

#include "librefall.h"

G_BEGIN_DECLS

/*
 * lf_server_relay_target:
 * A validated %LF_ONLINE_OPCODE_TARGET from a playing @account: sent on
 * as %LF_ONLINE_OPCODE_MEMBER_TARGET to the other playing members of its
 * group, with the room the server has the sender in.  Nothing happens
 * outside a group, and a member target that is not in the sender's group
 * is dropped (no one learns accounts through it).
 * Returns: the members it was sent to
 */
guint
lf_server_relay_target(
	LfServer    *server,
	const gchar *account,
	GVariant    *payload
);

/*
 * lf_server_relay_unit_target:
 * Tab targeting: a validated %LF_ONLINE_OPCODE_TARGET_UNIT from a playing
 * @account.  The server never trusts it: a foe must be one of the
 * sender's running room, a player one in the same room; anything else is
 * dropped.  It is sent on as %LF_ONLINE_OPCODE_UNIT_TARGET (the sender's
 * body id first) to every other player of the room, so their frames show
 * the target-of-target and their /assist finds the same unit by id.  It
 * decides nothing: blows and spells stay the world's own.
 * Returns: the players it was sent to
 */
guint
lf_server_relay_unit_target(
	LfServer    *server,
	const gchar *account,
	GVariant    *payload
);

/*
 * lf_server_relay_foe_targets:
 * Tab targeting: at most every LF_SERVER_FOE_TARGET_US, every running
 * room with players tells them which player each of its foes fights:
 * %LF_ONLINE_OPCODE_UNIT_TARGET with the foe's entity as the body (kind
 * player and the player's body id, or none when it stopped), when that
 * changed and again every LF_SERVER_FOE_TARGET_REPEAT_US for players who
 * came later.  The realm's own state, nothing the clients said.
 * Returns: the messages sent
 */
guint
lf_server_relay_foe_targets(
	LfServer *server,
	gint64    now_us
);

G_END_DECLS

#endif /* LF_SERVER_MULTIBOX_PRIVATE_H */
