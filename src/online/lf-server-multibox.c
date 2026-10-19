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
#include "online/lf-server-world-private.h"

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

guint
lf_server_relay_unit_target(
	LfServer    *server,
	const gchar *account,
	GVariant    *payload
){
	g_autoptr(GPtrArray) players = NULL;
	const gchar *room;
	guint64 body;
	guint64 id;
	guint8 kind;
	guint sent;
	guint i;

	g_return_val_if_fail(LF_IS_SERVER(server), 0);
	g_return_val_if_fail(account != NULL && payload != NULL, 0);

	g_variant_get(payload, "(yt)", &kind, &id);
	room = lf_server_get_player_room(server, account);
	body = lf_server_get_player_entity_id(server, account);
	if (room == NULL || body == 0)
		return 0;

	/* --- the unit must be in the sender's room --- */
	if (kind == LF_ONLINE_UNIT_TARGET_FOE) {
		LfServerFoeView view;

		if (lf_server_get_world(server) == NULL ||
		    !lf_server_world_get_foe(lf_server_get_world(server), room, id, &view))
			return 0;
	} else if (kind == LF_ONLINE_UNIT_TARGET_PLAYER) {
		const gchar *other;

		other = lf_server_find_player_by_entity(server, id);
		if (other == NULL || g_strcmp0(lf_server_get_player_room(server, other), room) != 0)
			return 0;
	}

	/* --- everyone else in the room hears it --- */
	players = lf_server_list_room_players(server, room);
	sent = 0;
	for (i = 0; players != NULL && i < players->len; i++) {
		const gchar *other;

		other = (const gchar *)g_ptr_array_index(players, i);
		if (g_strcmp0(other, account) == 0)
			continue;
		if (lf_server_send_to(server, other, LF_ONLINE_OPCODE_UNIT_TARGET,
		                      g_variant_new("(tyt)", body, kind, id)))
			sent++;
	}
	return sent;
}

/* --- the realm's foes' targets --- */

#define LF_SERVER_FOE_TARGET_US        (G_USEC_PER_SEC / 4)
#define LF_SERVER_FOE_TARGET_REPEAT_US (5 * G_USEC_PER_SEC)
#define FOE_TARGETS_KEY                "lf-server-foe-targets"

typedef struct {
	GHashTable *sent;       /* guint64* foe entity -> guint64* player body (0: none) */
	gint64      last_us;
	gint64      repeat_us;
} FoeTargets;

static void
foe_targets_free(gpointer data)
{
	g_hash_table_unref(((FoeTargets *)data)->sent);
	g_free(data);
}

typedef struct {
	LfServer *server;
	GArray   *pairs;    /* guint64 foe, guint64 body */
} FoeCollect;

static void
collect_foe(
	const LfServerFoeView *foe,
	gpointer               user_data
){
	FoeCollect *collect;
	guint64 body;

	collect = (FoeCollect *)user_data;
	body = foe->alive && foe->target != NULL ? lf_server_get_player_entity_id(collect->server, foe->target) : 0;
	g_array_append_val(collect->pairs, foe->entity);
	g_array_append_val(collect->pairs, body);
}

guint
lf_server_relay_foe_targets(
	LfServer *server,
	gint64    now_us
){
	g_auto(GStrv) accounts = NULL;
	g_autoptr(GHashTable) rooms = NULL;
	FoeTargets *state;
	GHashTableIter iter;
	gpointer key;
	gboolean repeat;
	guint sent;
	guint i;

	g_return_val_if_fail(LF_IS_SERVER(server), 0);

	state = (FoeTargets *)g_object_get_data(G_OBJECT(server), FOE_TARGETS_KEY);
	if (state == NULL) {
		state = g_new0(FoeTargets, 1);
		state->sent = g_hash_table_new_full(g_int64_hash, g_int64_equal, g_free, g_free);
		g_object_set_data_full(G_OBJECT(server), FOE_TARGETS_KEY, state, foe_targets_free);
	}
	if (lf_server_get_world(server) == NULL || now_us - state->last_us < LF_SERVER_FOE_TARGET_US)
		return 0;
	state->last_us = now_us;
	repeat = now_us - state->repeat_us >= LF_SERVER_FOE_TARGET_REPEAT_US;
	if (repeat)
		state->repeat_us = now_us;

	/* --- the rooms people play in --- */
	rooms = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	accounts = lf_server_list_players(server);
	for (i = 0; accounts != NULL && accounts[i] != NULL; i++) {
		const gchar *room;

		room = lf_server_get_player_room(server, accounts[i]);
		if (room != NULL)
			g_hash_table_add(rooms, g_strdup(room));
	}

	sent = 0;
	g_hash_table_iter_init(&iter, rooms);
	while (g_hash_table_iter_next(&iter, &key, NULL)) {
		g_autoptr(GArray) pairs = NULL;
		g_autoptr(GPtrArray) players = NULL;
		FoeCollect collect;
		guint p;

		pairs = g_array_new(FALSE, FALSE, sizeof(guint64));
		collect.server = server;
		collect.pairs = pairs;
		if (!lf_server_world_foreach_foe(lf_server_get_world(server), (const gchar *)key, collect_foe, &collect))
			continue;
		players = lf_server_list_room_players(server, (const gchar *)key);
		for (p = 0; p + 1 < pairs->len; p += 2) {
			guint64 foe;
			guint64 body;
			guint64 *before;
			guint k;

			foe = g_array_index(pairs, guint64, p);
			body = g_array_index(pairs, guint64, p + 1);
			before = (guint64 *)g_hash_table_lookup(state->sent, &foe);
			if ((before != NULL ? *before : 0) == body && !(repeat && body != 0))
				continue;
			g_hash_table_replace(state->sent, g_memdup2(&foe, sizeof(foe)), g_memdup2(&body, sizeof(body)));
			for (k = 0; players != NULL && k < players->len; k++) {
				if (lf_server_send_to(server, (const gchar *)g_ptr_array_index(players, k),
				                      LF_ONLINE_OPCODE_UNIT_TARGET,
				                      g_variant_new("(tyt)", foe,
				                                    (guint8)(body != 0 ? LF_ONLINE_UNIT_TARGET_PLAYER
				                                                       : LF_ONLINE_UNIT_TARGET_NONE),
				                                    body)))
					sent++;
			}
		}
	}
	return sent;
}
