/*
 * lf-server-world-private.h - how the server makes and drives its
 * shared world
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M17 unit U17.1.  Not installed, not scanned.
 */

#ifndef LF_SERVER_WORLD_PRIVATE_H
#define LF_SERVER_WORLD_PRIVATE_H

#include "librefall.h"

G_BEGIN_DECLS

/*
 * lf_server_world_new:
 * The shared world of @server (borrowed: the server owns it): reads the
 * realm clock and the receipt counter from the store and loads (or
 * creates, mode 0600) the receipt key.  It follows the server's
 * "player-joined", "player-left" and "room-opened" signals.
 */
LfServerWorld *
lf_server_world_new(
	LfServer  *server,
	GError   **error
);

/* the world messages (and U16.3's loot inside a server-run room) */
gboolean
lf_server_world_handle(
	LfServerWorld *self,
	const gchar   *account,
	guint          opcode,
	GVariant      *payload
);

/* one fixed tick of @step seconds */
void
lf_server_world_tick(
	LfServerWorld *self,
	gdouble        step
);

/* writes the clock, the counters, every character and every room memory */
gboolean
lf_server_world_save(
	LfServerWorld  *self,
	GError        **error
);

G_END_DECLS

#endif /* LF_SERVER_WORLD_PRIVATE_H */
