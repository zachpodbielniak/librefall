/*
 * lf-targeting-online.c - tab targeting on a realm
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The tab-targeting unit (docs/combat/targeting.org, "Online").  The
 * targeting source lists the other players' bodies from the client's
 * replicated entities (room positions moved into the engine's frame the
 * way the multibox does it: an exterior room is relative to its pixel's
 * scene origin); the amendment gives the player's own unit its realm id.
 * Realm foes' puppets get their realm ids from the world game's own
 * amendment (lf-world-game.c).  Nothing here decides a blow or a spell:
 * those stay the realm's (U17.5).
 *
 * This is the one path a target's realm id travels (the gaps pass,
 * batch 3): without tab targeting the classic target (the macro runner's,
 * /target and /assist) is reported here too when it is a realm foe, and
 * the multibox's own report carries only what has no realm id.
 */

#include "librefall.h"
#include "online/lf-targeting-online-private.h"
#include "online/lf-world-game-private.h"

#include <string.h>

typedef struct {
	guint8  kind;
	guint64 id;
} UnitTarget;

struct _LfTargetingOnline {
	LfSession      *session;       /* weak pointer */
	LfOnlineClient *client;        /* owned */
	LfTargeting    *targeting;     /* weak pointer */
	guint           source_id;
	gulong          message_id;
	gulong          state_id;
	gulong          changed_id;
	GHashTable     *heard;         /* guint64* body -> UnitTarget* */
	gchar          *party_seen;    /* the party target last frame */
	guint8          sent_kind;
	guint64         sent_id;
	gdouble         since_sent;
	guint           sent;
	gboolean        syncing;
};

static gboolean
online(LfTargetingOnline *self)
{
	return self->client != NULL && lf_online_client_get_state(self->client) == LF_ONLINE_STATE_ONLINE;
}

/* the offset from a room's frame to engine positions */
static gboolean
room_origin(
	LfTargetingOnline *self,
	gfloat            *origin
){
	LfOnlineSpaceKind kind;
	LfWorld *world;
	const gchar *room;
	gint x;
	gint y;

	memset(origin, 0, 3 * sizeof(gfloat));
	room = online(self) ? lf_online_client_get_room(self->client) : NULL;
	if (room == NULL || self->session == NULL || !lf_online_room_key_parse(room, &kind, &x, &y))
		return FALSE;
	if (kind != LF_ONLINE_SPACE_EXTERIOR)
		return TRUE;
	world = lf_session_get_world(self->session);
	return world != NULL && lf_world_get_overworld(world) != NULL &&
	       lf_overworld_get_pixel_scene_origin(lf_world_get_overworld(world), x, y, origin);
}

/* the group's member of a display name, and its slot among the others */
static LfPartyMember *
member_named(
	LfTargetingOnline *self,
	const gchar       *name,
	gint              *slot
){
	g_autoptr(GPtrArray) members = NULL;
	LfOnlineParty *party;
	const gchar *mine;
	gint other;
	guint i;

	*slot = 0;
	party = self->client != NULL ? lf_online_party_get_for_client(self->client) : NULL;
	if (party == NULL || name == NULL || !lf_online_party_in_group(party))
		return NULL;
	members = lf_online_party_get_members(party);
	mine = lf_online_client_get_account(self->client);
	other = 0;
	for (i = 0; i < members->len; i++) {
		LfPartyMember *m;

		m = (LfPartyMember *)g_ptr_array_index(members, i);
		if (g_strcmp0(m->account, mine) == 0)
			continue;
		other++;
		if (g_strcmp0(m->display_name, name) == 0) {
			*slot = other <= 4 ? other : 0;
			return m;
		}
	}
	return NULL;
}

/* --- the targeting source --- */

static void
list_peers(
	LfTargeting *targeting,
	GPtrArray   *units,
	gpointer     user_data
){
	g_autoptr(GArray) ids = NULL;
	LfTargetingOnline *self;
	gfloat origin[3];
	guint64 own;
	guint i;

	(void)targeting;
	self = (LfTargetingOnline *)user_data;
	if (!online(self) || !room_origin(self, origin))
		return;
	own = lf_online_client_get_entity_id(self->client);
	ids = lf_online_client_list_entities(self->client);
	for (i = 0; i < ids->len; i++) {
		g_autofree gchar *name = NULL;
		LfOnlineEntityKind kind;
		LfPartyMember *member;
		LfTargetUnit *unit;
		UnitTarget *heard;
		gdouble where[3];
		guint64 id;
		gint slot;

		id = g_array_index(ids, guint64, i);
		if (id == own || !lf_online_client_get_entity(self->client, id, &kind, &name, where, NULL, NULL) ||
		    kind != LF_ONLINE_ENTITY_PLAYER)
			continue;
		unit = lf_target_unit_new(LF_TARGET_KIND_PEER, id);
		unit->realm_id = id;
		unit->name = g_steal_pointer(&name);
		unit->position[0] = (gfloat)where[0] + origin[0];
		unit->position[1] = (gfloat)where[1] + origin[1];
		unit->position[2] = (gfloat)where[2] + origin[2];
		member = member_named(self, unit->name, &slot);
		if (member != NULL) {
			unit->reaction = LF_TARGET_REACTION_FRIENDLY;
			unit->member = TRUE;
			unit->party_slot = slot;
			unit->level = (gint)member->level;
			if (member->max_health > 0) {
				unit->health = (gfloat)member->health / (gfloat)member->max_health;
				unit->dead = member->health == 0;
			}
		}
		/* what it targets, as the room heard it */
		heard = (UnitTarget *)g_hash_table_lookup(self->heard, &id);
		if (heard != NULL && heard->kind != LF_ONLINE_UNIT_TARGET_NONE)
			unit->target_realm_id = heard->id;
		g_ptr_array_add(units, unit);
	}
}

static void
amend_player(
	LfTargeting  *targeting,
	LfTargetUnit *unit,
	gpointer      user_data
){
	LfTargetingOnline *self;
	UnitTarget *heard;

	(void)targeting;
	self = (LfTargetingOnline *)user_data;
	if (!online(self))
		return;
	if (unit->kind == LF_TARGET_KIND_ENTITY && unit->id == LF_ENTITY_PLAYER_LOAD_ID)
		unit->realm_id = lf_online_client_get_entity_id(self->client);
	/* what a realm unit fights or targets, as the realm said: a foe's
	 * player (the realm's own news), another player's target */
	if (unit->realm_id == 0 || unit->target_kind != LF_TARGET_KIND_NONE || unit->target_realm_id != 0)
		return;
	heard = (UnitTarget *)g_hash_table_lookup(self->heard, &unit->realm_id);
	if (heard != NULL && heard->kind != LF_ONLINE_UNIT_TARGET_NONE)
		unit->target_realm_id = heard->id;
}

/* --- the room's targets --- */

static void
on_message(
	LfOnlineClient *client,
	guint           opcode,
	GVariant       *payload,
	gpointer        user_data
){
	LfTargetingOnline *self;
	UnitTarget *heard;
	guint64 body;

	(void)client;
	self = (LfTargetingOnline *)user_data;
	if (opcode != LF_ONLINE_OPCODE_UNIT_TARGET)
		return;
	heard = g_new0(UnitTarget, 1);
	g_variant_get(payload, "(tyt)", &body, &heard->kind, &heard->id);
	g_hash_table_replace(self->heard, g_memdup2(&body, sizeof(body)), heard);
}

static void
on_state(
	LfOnlineClient *client,
	gint            state,
	gpointer        user_data
){
	LfTargetingOnline *self;

	(void)client;
	self = (LfTargetingOnline *)user_data;
	if (state == LF_ONLINE_STATE_ONLINE)
		return;
	g_hash_table_remove_all(self->heard);
	self->sent_kind = LF_ONLINE_UNIT_TARGET_NONE;
	self->sent_id = 0;
}

/* a member made the target: the party target too (M17's party spells) */
static void
on_target_changed(
	LfTargeting *targeting,
	gpointer     user_data
){
	g_autoptr(LfTargetUnit) unit = NULL;
	LfTargetingOnline *self;
	LfOnlineParty *party;
	LfPartyMember *member;
	gint slot;

	self = (LfTargetingOnline *)user_data;
	if (self->syncing || self->client == NULL)
		return;
	party = lf_online_party_get_for_client(self->client);
	if (party == NULL)
		return;
	unit = lf_targeting_get_target_unit(targeting);
	member = unit != NULL && unit->kind == LF_TARGET_KIND_PEER ? member_named(self, unit->name, &slot) : NULL;
	if (member == NULL)
		return;
	lf_online_party_set_target(party, member->account);
	g_free(self->party_seen);
	self->party_seen = g_strdup(member->account);
}

/* the party target set elsewhere: its body becomes the target */
static void
follow_party_target(LfTargetingOnline *self)
{
	LfOnlineParty *party;
	LfPartyMember *member;
	const gchar *account;
	LfTargetKind kind;
	guint64 id;

	party = lf_online_party_get_for_client(self->client);
	account = party != NULL ? lf_online_party_get_target(party) : NULL;
	if (g_strcmp0(account, self->party_seen) == 0)
		return;
	g_free(self->party_seen);
	self->party_seen = g_strdup(account);
	self->syncing = TRUE;
	if (account == NULL) {
		/* cleared (/cleartarget, another target): a member target goes */
		g_autoptr(LfTargetUnit) unit = NULL;
		gint slot;

		unit = lf_targeting_get_target_unit(self->targeting);
		if (unit != NULL && unit->kind == LF_TARGET_KIND_PEER && member_named(self, unit->name, &slot) != NULL)
			lf_targeting_clear_target(self->targeting);
	} else {
		g_autoptr(LfTargetUnit) body = NULL;

		member = lf_online_party_get_member(party, account);
		body = member != NULL ? lf_targeting_resolve(self->targeting, member->display_name) : NULL;
		if (body != NULL && body->kind == LF_TARGET_KIND_PEER &&
		    !(lf_targeting_get_target(self->targeting, &kind, &id) && kind == body->kind && id == body->id))
			lf_targeting_set_target(self->targeting, body->kind, body->id);
	}
	self->syncing = FALSE;
}

/* the player's target to the room, when it changed (and now and then) */
static void
report(
	LfTargetingOnline *self,
	gdouble            delta
){
	g_autoptr(LfTargetUnit) unit = NULL;
	guint8 kind;
	guint64 id;

	self->since_sent += delta;
	kind = LF_ONLINE_UNIT_TARGET_NONE;
	id = 0;
	if (lf_targeting_is_enabled(self->targeting))
		unit = lf_targeting_get_target_unit(self->targeting);
	if (unit != NULL && unit->realm_id != 0 && !unit->dead) {
		kind = unit->kind == LF_TARGET_KIND_PEER || unit->id == LF_ENTITY_PLAYER_LOAD_ID
		       ? LF_ONLINE_UNIT_TARGET_PLAYER : LF_ONLINE_UNIT_TARGET_FOE;
		id = unit->realm_id;
	} else if (!lf_targeting_is_enabled(self->targeting) && self->session != NULL) {
		/* classic targeting: the macro runner's target, a realm foe by its id */
		LfMacroRunner *runner;
		LfEntity *target;

		runner = lf_macro_runner_get_for_session(self->session);
		target = runner != NULL ? lf_macro_runner_get_target(runner) : NULL;
		if (target != NULL && lf_entity_get_health(target) > 0) {
			id = lf_world_game_find_entity(self->session, target);
			if (id != 0)
				kind = LF_ONLINE_UNIT_TARGET_FOE;
		}
	}
	if (self->since_sent < LF_TARGETING_ONLINE_MIN_SECONDS)
		return;
	if (kind == self->sent_kind && id == self->sent_id &&
	    (kind == LF_ONLINE_UNIT_TARGET_NONE || self->since_sent < LF_TARGETING_ONLINE_REPEAT_SECONDS))
		return;
	if (!lf_online_client_send(self->client, LF_ONLINE_OPCODE_TARGET_UNIT, g_variant_new("(yt)", kind, id)))
		return;
	self->sent_kind = kind;
	self->sent_id = id;
	self->since_sent = 0.0;
	self->sent++;
}

void
lf_targeting_online_update(
	LfTargetingOnline *self,
	gdouble            delta
){
	g_return_if_fail(self != NULL);
	if (self->targeting == NULL || !online(self))
		return;
	follow_party_target(self);
	report(self, delta);
}

/* --- life --- */

LfTargetingOnline *
lf_targeting_online_new(
	LfSession      *session,
	LfOnlineClient *client
){
	LfTargetingOnline *self;

	g_return_val_if_fail(LF_IS_SESSION(session), NULL);
	g_return_val_if_fail(LF_IS_ONLINE_CLIENT(client), NULL);

	self = g_new0(LfTargetingOnline, 1);
	self->session = session;
	g_object_add_weak_pointer(G_OBJECT(session), (gpointer *)&self->session);
	self->client = (LfOnlineClient *)g_object_ref(client);
	self->heard = g_hash_table_new_full(g_int64_hash, g_int64_equal, g_free, g_free);
	self->message_id = g_signal_connect(client, "message", G_CALLBACK(on_message), self);
	self->state_id = g_signal_connect(client, "state-changed", G_CALLBACK(on_state), self);
	self->targeting = lf_targeting_attach(session);
	g_object_add_weak_pointer(G_OBJECT(self->targeting), (gpointer *)&self->targeting);
	self->source_id = lf_targeting_add_source(self->targeting, "online", list_peers, amend_player, self, NULL);
	/* after the world game's amendment: the puppets have their realm ids */
	lf_targeting_set_source_late(self->targeting, self->source_id, TRUE);
	self->changed_id = g_signal_connect(self->targeting, "target-changed", G_CALLBACK(on_target_changed), self);
	return self;
}

void
lf_targeting_online_free(LfTargetingOnline *self)
{
	if (self == NULL)
		return;
	if (self->targeting != NULL) {
		lf_targeting_remove_source(self->targeting, self->source_id);
		g_signal_handler_disconnect(self->targeting, self->changed_id);
		g_object_remove_weak_pointer(G_OBJECT(self->targeting), (gpointer *)&self->targeting);
	}
	if (self->client != NULL) {
		g_signal_handler_disconnect(self->client, self->message_id);
		g_signal_handler_disconnect(self->client, self->state_id);
		g_clear_object(&self->client);
	}
	if (self->session != NULL)
		g_object_remove_weak_pointer(G_OBJECT(self->session), (gpointer *)&self->session);
	g_hash_table_unref(self->heard);
	g_free(self->party_seen);
	g_free(self);
}

gboolean
lf_targeting_online_get_unit_target(
	LfTargetingOnline *self,
	guint64            body,
	guint8            *kind,
	guint64           *id
){
	UnitTarget *heard;

	g_return_val_if_fail(self != NULL, FALSE);
	heard = (UnitTarget *)g_hash_table_lookup(self->heard, &body);
	if (kind != NULL)
		*kind = heard != NULL ? heard->kind : LF_ONLINE_UNIT_TARGET_NONE;
	if (id != NULL)
		*id = heard != NULL ? heard->id : 0;
	return heard != NULL;
}

guint
lf_targeting_online_get_sent_count(LfTargetingOnline *self)
{
	g_return_val_if_fail(self != NULL, 0);
	return self->sent;
}
