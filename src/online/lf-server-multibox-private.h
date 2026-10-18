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

G_END_DECLS

#endif /* LF_SERVER_MULTIBOX_PRIVATE_H */
