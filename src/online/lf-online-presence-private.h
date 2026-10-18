/*
 * lf-online-presence-private.h - the client's hand-over to its presence
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M16 unit U16.2.  Not installed and not introspected: only
 * lf-online-client.c makes a presence and feeds it.
 */

#ifndef LF_ONLINE_PRESENCE_PRIVATE_H
#define LF_ONLINE_PRESENCE_PRIVATE_H

#include "librefall.h"

G_BEGIN_DECLS

/* a presence for @client (weak: the client owns the presence) */
LfOnlinePresence *
lf_online_presence_new(LfOnlineClient *client);

/* a new connection starts: the roster, friends and channels go (the
 * chat log stays, so a reconnect keeps the conversation) */
void
lf_online_presence_reset(LfOnlinePresence *self);

/* the welcome arrived: the appearance is sent again */
void
lf_online_presence_welcomed(LfOnlinePresence *self);

/* whether @opcode is a server presence message */
gboolean
lf_online_presence_handles(guint opcode);

/* one validated server presence message */
void
lf_online_presence_handle(
	LfOnlinePresence *self,
	guint             opcode,
	GVariant         *payload
);

G_END_DECLS

#endif /* LF_ONLINE_PRESENCE_PRIVATE_H */
