/*
 * lf-server-finder-private.h - how the server runs its group finder
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M19 unit U19.1.  Not installed, not scanned.
 */

#ifndef LF_SERVER_FINDER_PRIVATE_H
#define LF_SERVER_FINDER_PRIVATE_H

#include "librefall.h"

G_BEGIN_DECLS

/*
 * lf_server_finder_new:
 * The finder of @server (borrowed: the server owns it), loaded from the
 * store's finder record (parked tickets, instances, completions).  It
 * follows the server's "player-joined" and "player-left", the world's
 * "foe-died" and the bots' "left".
 */
LfServerFinder *
lf_server_finder_new(
	LfServer  *server,
	GError   **error
);

/* a client's finder message; FALSE: not the finder's */
gboolean
lf_server_finder_handle(
	LfServerFinder *self,
	const gchar    *account,
	guint           opcode,
	GVariant       *payload
);

/* one realm tick: expiry, proposals, matching, instances, saving */
void
lf_server_finder_tick(LfServerFinder *self);

/*
 * May @account enter the room @key?  Rooms that are no instance always
 * admit; a finder instance admits its members (and a member of their
 * group while a seat is free or a bot can give one up); another
 * instance (an M12 delve) belongs to the first group inside.
 */
gboolean
lf_server_finder_admit(
	LfServerFinder  *self,
	const gchar     *account,
	const gchar     *key,
	GError         **error
);

/* @account entered the room @key (after the server admitted it) */
void
lf_server_finder_entered(
	LfServerFinder *self,
	const gchar    *account,
	const gchar    *key
);

/* @account left the room @key */
void
lf_server_finder_left_room(
	LfServerFinder *self,
	const gchar    *account,
	const gchar    *key
);

/* writes the finder record (tickets, instances without bots, stats) */
gboolean
lf_server_finder_save(
	LfServerFinder  *self,
	GError         **error
);

/* the server stops: save once and ignore the players dropped afterwards */
void
lf_server_finder_stop(LfServerFinder *self);

G_END_DECLS

#endif /* LF_SERVER_FINDER_PRIVATE_H */
