/*
 * lf-online-peers.c - the other players' bodies and name plates
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M16 unit U16.2.  See lf-online-peers-private.h.  The body's look
 * comes from the replicated flags (lf_online_player_flags_unpack()),
 * which the server builds from the owner's appearance message: another
 * client's data, so every value read is clamped.  Daggerfall's
 * townsfolk have no wave or bow records, so an emote shows as its chat
 * line and in the hook's "emote" field (a mod's body may pose); the
 * billboard keeps standing.
 */

#include "librefall.h"
#include "online/lf-online-peers-private.h"

#include <math.h>
#include <string.h>
#include <graylib.h>
#include <libregnum.h>

typedef struct {
	guint64        entity;
	LfPlayerBody  *body;
	gchar         *name;
	guint32        flags;
	gfloat         feet[3];
	gfloat         yaw;
	guint          seen;     /* the update that saw it last */
} Peer;

struct _LfOnlinePeers {
	GHashTable *peers;       /* guint64* entity -> Peer* */
	guint       update;
};

static void
peer_free(gpointer data)
{
	Peer *peer;

	peer = (Peer *)data;
	if (peer->body != NULL)
		lf_player_body_release_gpu(peer->body);
	g_clear_object(&peer->body);
	g_free(peer->name);
	g_free(peer);
}

LfOnlinePeers *
lf_online_peers_new(void)
{
	LfOnlinePeers *self;

	self = g_new0(LfOnlinePeers, 1);
	self->peers = g_hash_table_new_full(g_int64_hash, g_int64_equal, g_free, peer_free);
	return self;
}

void
lf_online_peers_free(LfOnlinePeers *self)
{
	if (self == NULL)
		return;
	g_hash_table_unref(self->peers);
	g_free(self);
}

void
lf_online_peers_clear(LfOnlinePeers *self)
{
	g_return_if_fail(self != NULL);
	g_hash_table_remove_all(self->peers);
}

guint
lf_online_peers_get_count(LfOnlinePeers *self)
{
	g_return_val_if_fail(self != NULL, 0);
	return g_hash_table_size(self->peers);
}

LfPlayerBody *
lf_online_peers_get_body(
	LfOnlinePeers *self,
	guint64        entity
){
	Peer *peer;

	g_return_val_if_fail(self != NULL, NULL);
	peer = (Peer *)g_hash_table_lookup(self->peers, &entity);
	return peer != NULL ? peer->body : NULL;
}

/* the body's archive from its flags: races without townsfolk sprites
 * and an unspecified gender fall back as the third-person body does */
static void
apply_look(Peer *peer)
{
	LfRace race;
	LfMobileGender gender;
	guint variant;

	lf_online_player_flags_unpack(peer->flags, &race, &gender, &variant, NULL, NULL, NULL, NULL);
	if (race == LF_RACE_NONE)
		race = LF_RACE_BRETON;
	if (gender == LF_MOBILE_GENDER_UNSPECIFIED)
		gender = LF_MOBILE_GENDER_MALE;
	lf_player_body_set_character(peer->body, race, gender, (gint)variant);
}

void
lf_online_peers_update(
	LfOnlinePeers  *self,
	LfOnlineClient *client,
	const gfloat   *origin,
	gdouble         delta
){
	g_autoptr(GArray) ids = NULL;
	GHashTableIter iter;
	gpointer value;
	guint i;

	g_return_if_fail(self != NULL);
	g_return_if_fail(LF_IS_ONLINE_CLIENT(client));
	g_return_if_fail(origin != NULL);

	self->update++;
	ids = lf_online_client_list_entities(client);
	for (i = 0; i < ids->len; i++) {
		g_autofree gchar *name = NULL;
		LfOnlineEntityKind kind;
		gdouble position[3];
		gdouble yaw;
		guint32 flags;
		guint64 id;
		Peer *peer;
		gfloat feet[3];

		id = g_array_index(ids, guint64, i);
		if (!lf_online_client_get_entity(client, id, &kind, &name, position, &yaw, &flags) ||
		    kind != LF_ONLINE_ENTITY_PLAYER)
			continue;
		peer = (Peer *)g_hash_table_lookup(self->peers, &id);
		if (peer == NULL) {
			peer = g_new0(Peer, 1);
			peer->entity = id;
			peer->body = lf_player_body_new();
			peer->flags = flags;
			apply_look(peer);
			g_hash_table_insert(self->peers, g_memdup2(&id, sizeof(id)), peer);
		}
		if (peer->flags != flags) {
			peer->flags = flags;
			apply_look(peer);
		}
		if (g_strcmp0(peer->name, name) != 0) {
			g_free(peer->name);
			peer->name = g_steal_pointer(&name);
		}
		feet[0] = (gfloat)position[0] + origin[0];
		feet[1] = (gfloat)position[1] + origin[1];
		feet[2] = (gfloat)position[2] + origin[2];
		memcpy(peer->feet, feet, sizeof(feet));
		peer->yaw = (gfloat)yaw;
		lf_player_body_update(peer->body, feet, peer->yaw, delta);
		peer->seen = self->update;
	}

	/* gone from the room (or out of interest): their bodies go */
	g_hash_table_iter_init(&iter, self->peers);
	while (g_hash_table_iter_next(&iter, NULL, &value)) {
		if (((Peer *)value)->seen != self->update)
			g_hash_table_iter_remove(&iter);
	}
}

gchar *
lf_online_peers_looks_text(
	LfOnlinePresence *presence,
	guint64           entity
){
	GVariant *looks;
	GVariantIter iter;
	const gchar *slot;
	const gchar *look;
	GString *text;

	text = g_string_new(NULL);
	looks = presence != NULL ? lf_online_presence_get_peer_looks(presence, entity) : NULL;
	if (looks != NULL) {
		g_variant_iter_init(&iter, looks);
		while (g_variant_iter_next(&iter, "(&s&s)", &slot, &look))
			g_string_append_printf(text, "%s%s=%s", text->len > 0 ? ";" : "", slot, look);
	}
	return g_string_free(text, FALSE);
}

guint
lf_online_peers_draw(
	LfOnlinePeers    *self,
	LfOnlinePresence *presence,
	LfHookBus        *hooks,
	LfAssets         *assets,
	const gfloat     *eye
){
	GHashTableIter iter;
	gpointer value;
	gboolean offer;
	guint drawn;

	g_return_val_if_fail(self != NULL, 0);
	g_return_val_if_fail(eye != NULL, 0);

	drawn = 0;
	offer = hooks != NULL && lf_hook_bus_get_handler_count(hooks, LF_HOOK_PEER_BODY_DRAW) > 0;
	g_hash_table_iter_init(&iter, self->peers);
	while (g_hash_table_iter_next(&iter, NULL, &value)) {
		Peer *peer;

		peer = (Peer *)value;
		/* the gaps batch 2 integration: the eye inside the body (a
		 * follower's camera at its leader's back) draws nothing, a mod's
		 * body neither */
		if (hypotf(peer->feet[0] - eye[0], peer->feet[2] - eye[2]) < LF_ONLINE_PEERS_NEAR &&
		    eye[1] >= peer->feet[1] - 0.5f)
			continue;
		if (offer) {
			g_autoptr(LfHookEvent) event = NULL;
			LfRace race;
			LfMobileGender gender;
			LfOnlineEmote emote;
			guint party;

			lf_online_player_flags_unpack(peer->flags, &race, &gender, NULL, &emote, &party, NULL,
			                              NULL);
			event = lf_hook_event_new(LF_HOOK_PEER_BODY_DRAW);
			lf_hook_event_set_int(event, "entity", (gint64)peer->entity);
			lf_hook_event_set_string(event, "name", peer->name != NULL ? peer->name : "");
			lf_hook_event_set_string(event, "race", lf_enum_to_nick(LF_TYPE_RACE, (gint)race));
			lf_hook_event_set_string(event, "gender",
			                         lf_enum_to_nick(LF_TYPE_MOBILE_GENDER, (gint)gender));
			lf_hook_event_set_string(event, "emote",
			                         lf_enum_to_nick(LF_TYPE_ONLINE_EMOTE, (gint)emote));
			lf_hook_event_set_int(event, "party-slot", (gint64)party);
			lf_hook_event_set_double(event, "x", peer->feet[0]);
			lf_hook_event_set_double(event, "y", peer->feet[1]);
			lf_hook_event_set_double(event, "z", peer->feet[2]);
			lf_hook_event_set_double(event, "yaw", peer->yaw);
			lf_hook_event_set_boolean(event, "walking", lf_player_body_is_walking(peer->body));
			/* M21 integration: the worn looks (transmog) a body of a
			 * mod's own can draw: "slot=appearance;..." */
			{
				g_autofree gchar *looks = NULL;

				looks = lf_online_peers_looks_text(presence, peer->entity);
				lf_hook_event_set_string(event, "looks", looks);
			}
			/* consumed: a mod drew this body its own way */
			if (lf_hook_bus_emit(hooks, event))
				continue;
		}
		if (assets != NULL) {
			lf_player_body_draw(peer->body, assets, eye);
			drawn++;
		}
	}
	return drawn;
}

gchar *
lf_online_peers_plate_text(
	LfOnlinePeers    *self,
	LfOnlinePresence *presence,
	guint64           entity
){
	LfOnlineRosterEntry *entry;
	LfOnlineRole role;
	const gchar *tag;
	const gchar *name;
	Peer *peer;

	g_return_val_if_fail(self != NULL, NULL);

	peer = (Peer *)g_hash_table_lookup(self->peers, &entity);
	if (peer == NULL)
		return NULL;
	entry = presence != NULL ? lf_online_presence_find_entity(presence, entity) : NULL;
	name = entry != NULL ? lf_online_roster_entry_get_display_name(entry) : peer->name;
	if (name == NULL || name[0] == '\0')
		return NULL;
	/* the guild tag is M20's slot; the staff are marked */
	tag = entry != NULL ? lf_online_roster_entry_get_guild_tag(entry) : "";
	lf_online_player_flags_unpack(peer->flags, NULL, NULL, NULL, NULL, NULL, &role, NULL);
	return g_strdup_printf("%s%s%s%s%s", role == LF_ONLINE_ROLE_ADMIN ? LF_TR("[Admin] ")
	                                    : role == LF_ONLINE_ROLE_MODERATOR ? LF_TR("[Mod] ") : "",
	                       name, tag[0] != '\0' ? " <" : "", tag, tag[0] != '\0' ? ">" : "");
}

/* the plate's colour: the party slot's hue, the staff gold, others white */
static GrlColor *
plate_colour(guint32 flags)
{
	static const guint8 hues[6][3] = {
		{ 120, 200, 255 }, { 140, 235, 140 }, { 255, 170, 90 },
		{ 230, 130, 230 }, { 255, 235, 110 }, { 120, 235, 220 }
	};
	LfOnlineRole role;
	guint party;

	lf_online_player_flags_unpack(flags, NULL, NULL, NULL, NULL, &party, &role, NULL);
	if (party > 0)
		return grl_color_new(hues[(party - 1) % 6][0], hues[(party - 1) % 6][1],
		                     hues[(party - 1) % 6][2], 255);
	if (role != LF_ONLINE_ROLE_PLAYER)
		return grl_color_new(250, 210, 90, 255);
	return grl_color_new(240, 240, 235, 255);
}

/* how long a chat bubble stays over a speaker */
#define BUBBLE_SECONDS (6)
#define BUBBLE_CHARS (48)

/* the newest say or yell of @entity within BUBBLE_SECONDS, or NULL */
static gchar *
bubble_text(
	GPtrArray *lines,
	guint64    entity,
	gint64     now
){
	gint i;
	guint looked;

	looked = 0;
	for (i = (gint)lines->len - 1; i >= 0 && looked < 64; i--, looked++) {
		LfOnlineChatLine *line;
		LfOnlineChatChannel channel;
		const gchar *text;

		line = (LfOnlineChatLine *)g_ptr_array_index(lines, (guint)i);
		if (now - lf_online_chat_line_get_time(line) > BUBBLE_SECONDS)
			break;
		channel = lf_online_chat_line_get_channel(line);
		if (lf_online_chat_line_get_entity(line) != entity || lf_online_chat_line_is_hidden(line) ||
		    (channel != LF_ONLINE_CHAT_SAY && channel != LF_ONLINE_CHAT_YELL))
			continue;
		text = lf_online_chat_line_get_text(line);
		if (g_utf8_strlen(text, -1) > BUBBLE_CHARS) {
			g_autofree gchar *head = g_utf8_substring(text, 0, BUBBLE_CHARS - 3);

			return g_strconcat(head, "...", NULL);
		}
		return g_strdup(text);
	}
	return NULL;
}

guint
lf_online_peers_draw_plates(
	LfOnlinePeers    *self,
	LfOnlinePresence *presence,
	const gfloat     *eye,
	const gfloat     *target,
	gfloat            fovy,
	gint              width,
	gint              height,
	gfloat            max_distance
){
	static const gfloat up[3] = { 0.0f, 1.0f, 0.0f };
	g_autoptr(GPtrArray) lines = NULL;
	GHashTableIter iter;
	gpointer value;
	guint drawn;
	gint64 now;

	g_return_val_if_fail(self != NULL, 0);
	g_return_val_if_fail(eye != NULL && target != NULL, 0);

	drawn = 0;
	lines = presence != NULL ? lf_online_presence_get_lines(presence) : NULL;
	now = g_get_real_time() / G_USEC_PER_SEC;
	g_hash_table_iter_init(&iter, self->peers);
	while (g_hash_table_iter_next(&iter, NULL, &value)) {
		g_autoptr(GrlColor) colour = NULL;
		g_autoptr(GrlColor) shade = NULL;
		g_autofree gchar *text = NULL;
		g_autofree gchar *bubble = NULL;
		LrgWaypointIndicator at;
		Peer *peer;
		gfloat head[3];
		gfloat dx;
		gfloat dy;
		gfloat dz;
		gint size;
		gint text_width;

		peer = (Peer *)value;
		head[0] = peer->feet[0];
		head[1] = peer->feet[1] + LF_ONLINE_PEERS_PLATE_HEIGHT;
		head[2] = peer->feet[2];
		dx = head[0] - eye[0];
		dy = head[1] - eye[1];
		dz = head[2] - eye[2];
		if (sqrtf(dx * dx + dy * dy + dz * dz) > max_distance)
			continue;
		if (!lrg_waypoint_indicator_compute(&at, eye, target, up, fovy, (gfloat)width,
		                                    (gfloat)height, 0.0f, head) ||
		    !at.on_screen || at.behind)
			continue;
		text = lf_online_peers_plate_text(self, presence, peer->entity);
		if (text == NULL)
			continue;
		/* nearer plates read larger */
		size = at.depth < 10.0f ? 16 : at.depth < 30.0f ? 14 : 12;
		text_width = grl_measure_text(text, size);
		shade = grl_color_new(0, 0, 0, 120);
		colour = plate_colour(peer->flags);
		grl_draw_rectangle((gint)at.x - text_width / 2 - 3, (gint)at.y - size - 2, text_width + 6,
		                   size + 4, shade);
		grl_draw_text(text, (gint)at.x - text_width / 2, (gint)at.y - size, size, colour);
		/* a chat bubble: the speaker's last line above the name */
		bubble = lines != NULL ? bubble_text(lines, peer->entity, now) : NULL;
		if (bubble != NULL) {
			g_autoptr(GrlColor) paper = grl_color_new(245, 240, 225, 220);
			g_autoptr(GrlColor) ink = grl_color_new(30, 25, 20, 255);
			gint bubble_width;

			bubble_width = grl_measure_text(bubble, 12);
			grl_draw_rectangle((gint)at.x - bubble_width / 2 - 4, (gint)at.y - size - 22,
			                   bubble_width + 8, 16, paper);
			grl_draw_text(bubble, (gint)at.x - bubble_width / 2, (gint)at.y - size - 20, 12, ink);
		}
		drawn++;
	}
	return drawn;
}

void
lf_online_peers_release_gpu(LfOnlinePeers *self)
{
	GHashTableIter iter;
	gpointer value;

	g_return_if_fail(self != NULL);
	g_hash_table_iter_init(&iter, self->peers);
	while (g_hash_table_iter_next(&iter, NULL, &value))
		lf_player_body_release_gpu(((Peer *)value)->body);
}
