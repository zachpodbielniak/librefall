/*
 * lf-server-multibox.c - the server's side of multiboxing
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M16 unit U16.4.  The server never decides what a player targets; it
 * only tells the player's group, so their /assist can pick the same foe
 * in their own world (each client runs its own foes until M17's
 * server-run rooms) or the same member.  The realm's token bucket limits
 * how often a client may send it, like every other message.
 */

#include "librefall.h"
#include "online/lf-server-multibox-private.h"

guint
lf_server_relay_target(
	LfServer    *server,
	const gchar *account,
	GVariant    *payload
){
	g_auto(GStrv) members = NULL;
	const gchar *room;
	const gchar *name;
	const gchar *target;
	guint8 kind;
	gdouble x;
	gdouble y;
	gdouble z;
	guint sent;
	guint i;

	g_return_val_if_fail(LF_IS_SERVER(server), 0);
	g_return_val_if_fail(account != NULL && payload != NULL, 0);

	members = lf_server_groups_list_members(lf_server_get_groups(server), account);
	if (members == NULL)
		return 0;
	g_variant_get(payload, "(y&s&sddd)", &kind, &name, &target, &x, &y, &z);
	if (kind == LF_MULTIBOX_TARGET_MEMBER && !g_strv_contains((const gchar * const *)members, target))
		return 0;
	room = lf_server_get_player_room(server, account);
	sent = 0;
	for (i = 0; members[i] != NULL; i++) {
		if (g_strcmp0(members[i], account) == 0)
			continue;
		if (lf_server_send_to(server, members[i], LF_ONLINE_OPCODE_MEMBER_TARGET,
		                      g_variant_new("(ssyssddd)", account, room != NULL ? room : "", kind, name,
		                                    target, x, y, z)))
			sent++;
	}
	return sent;
}
