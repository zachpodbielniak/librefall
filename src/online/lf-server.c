/*
 * lf-server.c - the librefall realm server
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M16 unit U16.1.  The flow of one connection:
 *
 *   connected  -> must send HELLO within hello-timeout; anything else
 *                 is a protocol refusal
 *   HELLO      -> version check (protocol and major.minor), the address's
 *                 log-in token bucket, then the account worker; while it
 *                 works the connection may send nothing
 *   welcome    -> realm login (one seat per account, capacity), the
 *                 profile from the store, an entity id
 *   playing    -> every message passes the realm's sequence and token
 *                 bucket check; ENTER moves the player into a room,
 *                 INPUT moves the body (clamped to max-speed), ACK
 *                 advances replication, PING keeps the seat
 *   leaving    -> REFUSE (or BYE) and a short grace for the bytes to
 *                 flush, then the connection is closed and the profile
 *                 saved
 *
 * Nothing a client sends is trusted beyond its own input: positions are
 * integrated on the server, rooms are checked against the room key
 * grammar, and replicated state is built by the server alone.
 */

#include "librefall.h"
#include "online/lf-server-multibox-private.h"
#include "online/lf-server-groups-private.h"
#include "online/lf-server-world-private.h"
#include "online/lf-server-bots-private.h"
#include "online/lf-server-finder-private.h"
#include "online/lf-server-pvp-private.h"
#include "online/lf-server-raids-private.h"
#include "online/lf-online-datagram-private.h"
#include "online/lf-online-tls-private.h"

#include <math.h>
#include <string.h>
#include <unistd.h>
#include <glib/gstdio.h>
#include <libregnum.h>

/* the realm's fixed tick is 50 ms (LrgMmoRealm) */
#define TICK_HZ (20)

/* how long a refused connection keeps its socket to flush the refusal */
#define CLOSE_GRACE_US (250 * G_TIME_SPAN_MILLISECOND)

/* a replication page not acknowledged within this is sent again */
#define PAGE_RESEND_US (G_TIME_SPAN_SECOND)

/* a state message goes out at least this often, even when nothing moved */
#define STATE_KEEPALIVE_US (G_TIME_SPAN_SECOND)

/* profiles and the realm are written this often while players play */
#define AUTOSAVE_US (60 * G_TIME_SPAN_SECOND)

/* replicator: entities and cell size relative to the interest radius */
#define MAX_ENTITIES (65536)

/* origins the log-in gate tracks */
#define GATE_ORIGINS (4096)

/* G1: steps in a row the walk data may refuse before the client's way is taken (two seconds) */
#define STEP_REFUSALS (40)

/* G1: how near the shared border a body must stand for a pixel crossing to be a walk */
#define BORDER_REACH (32.0)

typedef struct _Peer Peer;

struct _LfServerRoom {
	GObject            parent_instance;
	LfServer          *server;     /* borrowed: the server owns its rooms */
	gchar             *key;
	LfOnlineSpaceKind  kind;
	guint              players;
	GHashTable        *objects;    /* object id -> guint64* entity id */
};

G_DEFINE_FINAL_TYPE(LfServerRoom, lf_server_room, G_TYPE_OBJECT)

struct _Peer {
	guint32           peer_id;
	gchar            *origin;
	gint64            connected_us;
	guint             generation;    /* matches the async login to this peer */
	gboolean          authenticating;
	LfServerIdentity *identity;
	guint64           entity_id;
	gchar            *room;
	gdouble           pos[3];
	guint             refused_steps; /* G1: steps in a row the walk data refused */
	gdouble           yaw;
	guint64           last_input;
	gint64            last_input_us;
	guint64           sent_ack;
	gint64            last_state_us;
	guint64           out_sequence;
	guint64           pre_auth_sequence;
	guint             strikes;
	guint64           pending_page;
	gint64            pending_sent_us;
	gint64            close_at_us;   /* nonzero: closing */
	gint64            created;       /* the profile's created time */
	gchar            *role;
	guint32           flags;         /* the body's flags (U16.2: look, pose, role) */
	gboolean          bot;           /* U17.3: a local session, no connection */
	LfDatagramEnd    *datagram;      /* the gaps unit: the room state's DTLS channel */
	gboolean          datagram_up;   /* the client said its end is up */
};

struct _LfServer {
	GObject           parent_instance;
	LfServerConfig   *config;
	LfServerStore    *store;
	LfServerAccounts *accounts;
	LfServerSocial   *social;      /* U16.2: chat, roster, friends, moderation */
	LfServerGroups   *groups;      /* U16.3 */
	LfServerWorld    *world;       /* U17.1 */
	LfServerBots     *bots;        /* U17.3 */
	LfServerFinder   *finder;      /* U19.1 */
	LfServerPvp      *pvp;         /* U19.2 */
	LfServerRaids    *raids;       /* M19 U19.3 */
	LfServerContent  *content;     /* M19 (U19.4) */
	GHashTable       *by_account;  /* account -> Peer* (borrowed), U17.3 */
	GTlsCertificate  *certificate;
	LrgNetServer     *net;
	LrgMmoRealm      *realm;
	LrgMmoReplicator *replicator;
	LrgMmoGate       *auth_gate;
	GHashTable       *peers;       /* peer id -> Peer* */
	GHashTable       *rooms;       /* key -> LfServerRoom* (owned) */
	GHashTable       *zones;       /* room keys registered with the realm */
	gchar            *realm_name;
	gchar            *motd;
	gint64            realm_created;
	guint64           next_entity;
	guint64           logins;
	guint             peak_players;
	guint             source_id;
	gint64            last_iterate_us;
	gint64            last_autosave_us;
	guint             generation;
	gboolean          running;
	gboolean          iterating;
	guint64           dropped;
	guint64           clamped;

	/* M16 (U16.5): server-side mods */
	LfServerMods     *mods;
	GMainContext     *context;     /* where the poll source runs */
	guint64           tick;        /* the realm's last fixed tick */
	LfServerMarket   *market;      /* M18: trade and the auction houses */
	LfServerCrafting *crafting;    /* M18 (U18.2): professions and crafting orders */
	LfServerEstate   *estate;      /* M18: deeds, businesses, investments, the warden */

	/* the gaps unit: the datagram channel's credentials and counts */
	GHashTable       *names;             /* the gaps unit: folded display name -> account */
	GHashTable       *name_of;           /* account -> its folded name in @names */
	gchar            *datagram_dir;      /* private: the server's DTLS certificate, peers' anchors */
	gchar            *datagram_cert;     /* paths of the current certificate and key */
	gchar            *datagram_key;
	gchar            *datagram_cert_pem; /* sent in every offer */
	gint64            datagram_renew;    /* Unix seconds: issue a new one after this */
	guint             datagram_serial;
	LfServerDatagramStats datagram_stats;
};

G_DEFINE_FINAL_TYPE(LfServer, lf_server, G_TYPE_OBJECT)

enum {
	SIGNAL_PLAYER_JOINED,
	SIGNAL_PLAYER_LEFT,
	SIGNAL_ROOM_OPENED,
	SIGNAL_ROOM_CLOSED,
	SIGNAL_BOT_MESSAGE,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

static void server_refuse(LfServer *self, Peer *peer, LfOnlineRefusal reason, const gchar *message);
static void leave_room(LfServer *self, Peer *peer);
static void handle_datagram_request(LfServer *self, Peer *peer, GVariant *payload);
static void handle_datagram_status(LfServer *self, Peer *peer, GVariant *payload);

/* ------------------------------------------------------------------ */
/* Rooms                                                              */

static void
lf_server_room_finalize(GObject *object)
{
	LfServerRoom *self;

	self = LF_SERVER_ROOM(object);
	g_clear_pointer(&self->key, g_free);
	g_clear_pointer(&self->objects, g_hash_table_unref);

	G_OBJECT_CLASS(lf_server_room_parent_class)->finalize(object);
}

static void
lf_server_room_class_init(LfServerRoomClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_server_room_finalize;
}

static void
lf_server_room_init(LfServerRoom *self)
{
	self->objects = g_hash_table_new_full(g_direct_hash, g_direct_equal, NULL, g_free);
}

const gchar *
lf_server_room_get_key(LfServerRoom *self)
{
	g_return_val_if_fail(LF_IS_SERVER_ROOM(self), NULL);
	return self->key;
}

LfOnlineSpaceKind
lf_server_room_get_kind(LfServerRoom *self)
{
	g_return_val_if_fail(LF_IS_SERVER_ROOM(self), LF_ONLINE_SPACE_EXTERIOR);
	return self->kind;
}

guint
lf_server_room_get_player_count(LfServerRoom *self)
{
	g_return_val_if_fail(LF_IS_SERVER_ROOM(self), 0);
	return self->players;
}

guint
lf_server_room_get_object_count(LfServerRoom *self)
{
	g_return_val_if_fail(LF_IS_SERVER_ROOM(self), 0);
	return g_hash_table_size(self->objects);
}

guint64
lf_server_room_publish(
	LfServerRoom        *self,
	guint32              object_id,
	LfOnlineEntityKind   kind,
	const gchar         *name,
	gdouble              x,
	gdouble              y,
	gdouble              z,
	gdouble              yaw,
	guint32              flags,
	GError             **error
){
	g_autoptr(GBytes) state = NULL;
	g_autoptr(GError) local = NULL;
	guint64 *entity;
	guint64 id;
	gboolean created;
	gdouble at[3];

	g_return_val_if_fail(LF_IS_SERVER_ROOM(self), 0);

	if (self->server == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "room %s is closed", self->key);
		return 0;
	}
	if (kind == LF_ONLINE_ENTITY_PLAYER || kind > LF_ONLINE_ENTITY_PROP) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "room objects are foes, doors, loot, objects, people or props");
		return 0;
	}
	if (name != NULL && (strlen(name) > 64 || !g_utf8_validate(name, -1, NULL))) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "object names are up to 64 bytes");
		return 0;
	}

	entity = (guint64 *)g_hash_table_lookup(self->objects, GUINT_TO_POINTER(object_id));
	created = entity == NULL;
	id = created ? self->server->next_entity : *entity;
	state = lf_online_entity_state_new(kind, name, yaw, flags);
	/* G1: an exterior room's objects live in the overworld zone, in its frame */
	{
		gdouble here[3];

		here[0] = x;
		here[1] = y;
		here[2] = z;
		lf_online_room_to_overworld(self->key, here, at);
	}
	if (!lrg_mmo_replicator_upsert(self->server->replicator, id,
	                               lf_online_room_replication_zone(self->key), at[0], at[1], at[2],
	                               state, &local)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "room %s: %s", self->key,
		            local->message);
		return 0;
	}
	if (created) {
		self->server->next_entity++;
		g_hash_table_insert(self->objects, GUINT_TO_POINTER(object_id),
		                    g_memdup2(&id, sizeof(id)));
	}
	return id;
}

gboolean
lf_server_room_remove(
	LfServerRoom *self,
	guint32       object_id
){
	guint64 *entity;

	g_return_val_if_fail(LF_IS_SERVER_ROOM(self), FALSE);

	entity = (guint64 *)g_hash_table_lookup(self->objects, GUINT_TO_POINTER(object_id));
	if (entity == NULL)
		return FALSE;
	if (self->server != NULL)
		lrg_mmo_replicator_remove(self->server->replicator, *entity);
	g_hash_table_remove(self->objects, GUINT_TO_POINTER(object_id));
	return TRUE;
}

/* removes every object of @room from the replicator and detaches it */
static void
room_close(
	LfServer     *self,
	LfServerRoom *room
){
	GHashTableIter iter;
	gpointer value;

	g_hash_table_iter_init(&iter, room->objects);
	while (g_hash_table_iter_next(&iter, NULL, &value))
		lrg_mmo_replicator_remove(self->replicator, *(guint64 *)value);
	g_hash_table_remove_all(room->objects);
	room->server = NULL;
}

static LfServerRoom *
open_room(
	LfServer     *self,
	const gchar  *key,
	GError      **error
){
	g_autoptr(GError) local = NULL;
	LfServerRoom *room;
	LfOnlineSpaceKind kind;

	room = (LfServerRoom *)g_hash_table_lookup(self->rooms, key);
	if (room != NULL)
		return room;
	if (!lf_online_room_key_parse(key, &kind, NULL, NULL)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "not a room: %s", key);
		return NULL;
	}
	if (g_hash_table_size(self->rooms) >= lf_server_config_get_max_rooms(self->config)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED,
		            "the realm has too many open places; try again later");
		return NULL;
	}
	/* the realm keeps each zone registered; rooms come and go over it */
	if (!g_hash_table_contains(self->zones, key)) {
		if (!lrg_mmo_realm_add_zone(self->realm, key,
		                            lf_server_config_get_room_capacity(self->config), &local)) {
			g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "room %s: %s", key, local->message);
			return NULL;
		}
		g_hash_table_add(self->zones, g_strdup(key));
	}

	room = (LfServerRoom *)g_object_new(LF_TYPE_SERVER_ROOM, NULL);
	room->server = self;
	room->key = g_strdup(key);
	room->kind = kind;
	g_hash_table_insert(self->rooms, g_strdup(key), room);
	g_signal_emit(self, signals[SIGNAL_ROOM_OPENED], 0, room);
	return room;
}

/* closes rooms nobody is in and that publish nothing */
static void
sweep_rooms(LfServer *self)
{
	GHashTableIter iter;
	gpointer value;
	g_autoptr(GPtrArray) closed = NULL;
	guint i;

	closed = g_ptr_array_new_with_free_func(g_free);
	g_hash_table_iter_init(&iter, self->rooms);
	while (g_hash_table_iter_next(&iter, NULL, &value)) {
		LfServerRoom *room;

		room = (LfServerRoom *)value;
		if (room->players == 0 && g_hash_table_size(room->objects) == 0)
			g_ptr_array_add(closed, g_strdup(room->key));
	}
	for (i = 0; i < closed->len; i++) {
		const gchar *key;

		key = (const gchar *)g_ptr_array_index(closed, i);
		room_close(self, (LfServerRoom *)g_hash_table_lookup(self->rooms, key));
		g_hash_table_remove(self->rooms, key);
		g_signal_emit(self, signals[SIGNAL_ROOM_CLOSED], 0, key);
	}
}

/* ------------------------------------------------------------------ */
/* Peers                                                              */

static void
peer_free(gpointer data)
{
	Peer *peer;

	peer = (Peer *)data;
	g_clear_pointer(&peer->identity, lf_server_identity_unref);
	g_free(peer->origin);
	g_free(peer->room);
	g_free(peer->role);
	lf_datagram_end_free(peer->datagram);
	g_free(peer);
}

/* the playing peer of @account: an index (U17.3: a realm full of bots
 * asks this for every foe and every player each tick) */
static Peer *
find_account(
	LfServer    *self,
	const gchar *account
){
	Peer *peer;

	if (account == NULL)
		return NULL;
	peer = (Peer *)g_hash_table_lookup(self->by_account, account);
	return peer != NULL && peer->identity != NULL && peer->close_at_us == 0 ? peer : NULL;
}

/* @peer plays as its identity's account from now on */
static void
index_peer(
	LfServer *self,
	Peer     *peer
){
	g_hash_table_replace(self->by_account, g_strdup(lf_server_identity_get_account(peer->identity)),
	                     peer);
}

/* @peer is going: out of the index (only its own entry) */
static void
unindex_peer(
	LfServer *self,
	Peer     *peer
){
	const gchar *account;

	if (peer->identity == NULL)
		return;
	account = lf_server_identity_get_account(peer->identity);
	if (g_hash_table_lookup(self->by_account, account) == peer)
		g_hash_table_remove(self->by_account, account);
}

/* encodes and queues one message; a full queue closes the connection */
static gboolean
send_message(
	LfServer       *self,
	Peer           *peer,
	LfOnlineOpcode  opcode,
	GVariant       *payload
){
	g_autoptr(GBytes) frame = NULL;
	g_autoptr(LrgNetMessage) message = NULL;
	g_autoptr(GError) error = NULL;

	/* U17.3: a bot has no connection: whoever runs it hears the message */
	if (peer->bot) {
		g_autoptr(GVariant) owned = NULL;

		owned = g_variant_ref_sink(payload);
		if (g_signal_has_handler_pending(self, signals[SIGNAL_BOT_MESSAGE], 0, FALSE))
			g_signal_emit(self, signals[SIGNAL_BOT_MESSAGE], 0,
			              lf_server_identity_get_account(peer->identity), (guint)opcode, owned);
		return TRUE;
	}
	frame = lf_online_encode(opcode, ++peer->out_sequence, payload, &error);
	if (frame == NULL) {
		g_warning("online server: cannot encode %s: %s",
		          lf_enum_to_nick(LF_TYPE_ONLINE_OPCODE, (gint)opcode), error->message);
		return FALSE;
	}
	message = lrg_net_message_new(LRG_NET_MESSAGE_TYPE_DATA, 0, peer->peer_id, frame);
	if (!lrg_net_server_send(self->net, peer->peer_id, message, &error)) {
		/* a reader too slow for its own state: drop it, never buffer forever */
		g_debug("online server: peer %u: %s", peer->peer_id, error->message);
		if (peer->close_at_us == 0)
			peer->close_at_us = g_get_monotonic_time();
		return FALSE;
	}
	return TRUE;
}

static void
send_notice(
	LfServer           *self,
	Peer               *peer,
	LfOnlineNoticeKind  kind,
	const gchar        *text
){
	send_message(self, peer, LF_ONLINE_OPCODE_NOTICE, g_variant_new("(us)", (guint32)kind, text));
}

/* refuses and closes after a grace period for the bytes to leave */
static void
server_refuse(
	LfServer        *self,
	Peer            *peer,
	LfOnlineRefusal  reason,
	const gchar     *message
){
	if (peer->close_at_us != 0)
		return;
	g_message("online server: refusing peer %u (%s): %s: %s", peer->peer_id, peer->origin,
	          lf_enum_to_nick(LF_TYPE_ONLINE_REFUSAL, (gint)reason), message);
	send_message(self, peer, LF_ONLINE_OPCODE_REFUSE,
	             g_variant_new("(ussu)", (guint32)reason, message, LF_VERSION_STRING,
	                           (guint32)LF_ONLINE_PROTOCOL_VERSION));
	peer->close_at_us = g_get_monotonic_time() + CLOSE_GRACE_US;
}

/* the profile of a player as stored */
static GVariant *
build_profile(Peer *peer)
{
	GVariantDict dict;

	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "display-name", "s",
	                      lf_server_identity_get_display_name(peer->identity));
	g_variant_dict_insert(&dict, "space", "s", peer->room != NULL ? peer->room : "");
	g_variant_dict_insert_value(&dict, "position",
	                            g_variant_new("(ddd)", peer->pos[0], peer->pos[1], peer->pos[2]));
	g_variant_dict_insert(&dict, "role", "s", peer->role != NULL ? peer->role : "player");
	g_variant_dict_insert(&dict, "created", "x", peer->created);
	g_variant_dict_insert(&dict, "last-seen", "x", g_get_real_time() / G_USEC_PER_SEC);
	return g_variant_dict_end(&dict);
}

static void
save_profile(
	LfServer *self,
	Peer     *peer
){
	g_autoptr(GError) error = NULL;

	/* guests are not kept */
	if (peer->identity == NULL || lf_server_identity_is_guest(peer->identity))
		return;
	if (!lf_server_store_save_account(self->store, lf_server_identity_get_account(peer->identity),
	                                  build_profile(peer), &error))
		g_warning("online server: %s", error->message);
}

static GVariant *
build_realm(LfServer *self)
{
	GVariantDict dict;

	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "name", "s", self->realm_name);
	g_variant_dict_insert(&dict, "created", "x", self->realm_created);
	g_variant_dict_insert(&dict, "motd", "s", self->motd);
	g_variant_dict_insert(&dict, "next-entity", "t", self->next_entity);
	g_variant_dict_insert(&dict, "protocol", "u", (guint32)LF_ONLINE_PROTOCOL_VERSION);
	return g_variant_dict_end(&dict);
}

static GVariant *
build_stats(LfServer *self)
{
	GVariantDict dict;

	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "logins", "t", self->logins);
	g_variant_dict_insert(&dict, "peak-players", "u", (guint32)self->peak_players);
	return g_variant_dict_end(&dict);
}

/* ------------------------------------------------------------------ */
/* The gaps unit: display names unique per realm                      */

/* whether another playing account (a bot too) goes by @folded now */
static gboolean
name_in_play(
	LfServer    *self,
	const gchar *folded,
	const gchar *account
){
	GHashTableIter iter;
	gpointer value;

	g_hash_table_iter_init(&iter, self->peers);
	while (g_hash_table_iter_next(&iter, NULL, &value)) {
		g_autofree gchar *other = NULL;
		Peer *peer;

		peer = (Peer *)value;
		if (peer->identity == NULL || peer->close_at_us != 0 ||
		    g_strcmp0(lf_server_identity_get_account(peer->identity), account) == 0)
			continue;
		other = g_utf8_casefold(lf_server_identity_get_display_name(peer->identity), -1);
		if (g_strcmp0(other, folded) == 0)
			return TRUE;
	}
	return FALSE;
}

/* whether @account may go by @folded: nobody else holds it or plays as it */
static gboolean
name_free(
	LfServer    *self,
	const gchar *folded,
	const gchar *account
){
	const gchar *owner;

	owner = (const gchar *)g_hash_table_lookup(self->names, folded);
	return (owner == NULL || g_strcmp0(owner, account) == 0) && !name_in_play(self, folded, account);
}

/* the index written at once: a claim survives a crash */
static void
save_names(LfServer *self)
{
	g_autoptr(GError) error = NULL;
	GVariantBuilder owners;
	GVariantDict dict;
	GHashTableIter iter;
	gpointer key;
	gpointer value;

	g_variant_builder_init(&owners, G_VARIANT_TYPE("a{ss}"));
	g_hash_table_iter_init(&iter, self->names);
	while (g_hash_table_iter_next(&iter, &key, &value))
		g_variant_builder_add(&owners, "{ss}", (const gchar *)key, (const gchar *)value);
	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert_value(&dict, "owners", g_variant_builder_end(&owners));
	if (!lf_server_store_save_realm_section(self->store, "names", g_variant_dict_end(&dict), &error))
		g_warning("online server: the index of names: %s", error->message);
}

/*
 * unique_name:
 * The name @account plays as: @wanted when nobody else holds it (a
 * registered account then holds it in the realm's index, giving up the
 * one it held before), else @wanted with the first free numeric suffix
 * ("Wren 2", the base shortened to fit), which is held instead.  Guests
 * hold nothing but never take a held name or one in play.  Returns a new
 * string; @renamed tells whether it differs from @wanted.
 */
static gchar *
unique_name(
	LfServer    *self,
	const gchar *account,
	gboolean     guest,
	const gchar *wanted,
	gboolean    *renamed
){
	g_autofree gchar *folded = NULL;
	g_autofree gchar *chosen = NULL;
	guint n;

	*renamed = FALSE;
	folded = g_utf8_casefold(wanted, -1);
	if (name_free(self, folded, account)) {
		chosen = g_strdup(wanted);
	} else {
		for (n = 2; n < 10000 && chosen == NULL; n++) {
			g_autofree gchar *suffix = g_strdup_printf(" %u", n);
			g_autofree gchar *base = g_strdup(wanted);
			g_autofree gchar *candidate = NULL;
			g_autofree gchar *candidate_folded = NULL;

			/* shorten the base by whole characters until the suffix fits */
			while (strlen(base) + strlen(suffix) > LF_ONLINE_MAX_DISPLAY_NAME && g_utf8_strlen(base, -1) > 1) {
				gchar *last = g_utf8_find_prev_char(base, base + strlen(base));

				*last = '\0';
				g_strchomp(base);
			}
			candidate = g_strconcat(base, suffix, NULL);
			if (!lf_online_display_name_is_valid(candidate))
				continue;
			candidate_folded = g_utf8_casefold(candidate, -1);
			if (name_free(self, candidate_folded, account)) {
				chosen = g_steal_pointer(&candidate);
				g_free(folded);
				folded = g_steal_pointer(&candidate_folded);
			}
		}
		if (chosen == NULL)
			chosen = g_strdup(wanted);
		*renamed = g_strcmp0(chosen, wanted) != 0;
	}
	if (!guest && g_strcmp0((const gchar *)g_hash_table_lookup(self->names, folded), account) != 0) {
		const gchar *before;

		before = (const gchar *)g_hash_table_lookup(self->name_of, account);
		if (before != NULL && g_strcmp0((const gchar *)g_hash_table_lookup(self->names, before), account) == 0)
			g_hash_table_remove(self->names, before);
		g_hash_table_replace(self->names, g_strdup(folded), g_strdup(account));
		g_hash_table_replace(self->name_of, g_strdup(account), g_strdup(folded));
		save_names(self);
	}
	return g_steal_pointer(&chosen);
}

const gchar *
lf_server_get_name_owner(
	LfServer    *self,
	const gchar *name
){
	g_autofree gchar *folded = NULL;

	g_return_val_if_fail(LF_IS_SERVER(self), NULL);
	g_return_val_if_fail(name != NULL, NULL);
	folded = g_utf8_casefold(name, -1);
	return (const gchar *)g_hash_table_lookup(self->names, folded);
}

static void
save_realm(LfServer *self)
{
	g_autoptr(GError) error = NULL;

	if (!lf_server_store_save_realm(self->store, build_realm(self), build_stats(self), &error))
		g_warning("online server: %s", error->message);
}

/* the player leaves its room: the realm zone and the replicated body */
static void
leave_room(
	LfServer *self,
	Peer     *peer
){
	LfServerRoom *room;

	if (peer->room == NULL)
		return;
	room = (LfServerRoom *)g_hash_table_lookup(self->rooms, peer->room);
	if (room != NULL && room->players > 0)
		room->players--;
	lrg_mmo_replicator_remove(self->replicator, peer->entity_id);
	/* U19.1: an instance knows who is inside */
	if (self->finder != NULL && peer->identity != NULL)
		lf_server_finder_left_room(self->finder, lf_server_identity_get_account(peer->identity),
		                           peer->room);
}

/* the connection is gone: log out and forget it */
static void
drop_peer(
	LfServer *self,
	guint32   peer_id
){
	Peer *peer;
	g_autofree gchar *account = NULL;

	/* out of the table first: the realm's session-ended must not find it */
	peer = (Peer *)g_hash_table_lookup(self->peers, GUINT_TO_POINTER(peer_id));
	if (peer == NULL)
		return;
	g_hash_table_steal(self->peers, GUINT_TO_POINTER(peer_id));
	if (peer->identity != NULL) {
		account = g_strdup(lf_server_identity_get_account(peer->identity));
		unindex_peer(self, peer);
		save_profile(self, peer);
		leave_room(self, peer);
		if (!peer->bot)
			lrg_mmo_replicator_forget(self->replicator, peer_id);
		lrg_mmo_realm_logout(self->realm, peer_id);
	}
	peer_free(peer);
	/* U16.2: off the roster, friends told (the peer is gone already) */
	if (account != NULL && self->social != NULL)
		lf_server_social_player_left(self->social, account);
	if (account != NULL)
		g_signal_emit(self, signals[SIGNAL_PLAYER_LEFT], 0, account);
}

/* ------------------------------------------------------------------ */
/* Login                                                              */

/* U17.3: a bot gives up its seat for a player: the realm's bots first
 * (they leave their groups), else any bot a mod or test added */
static gboolean
yield_seat(LfServer *self)
{
	GHashTableIter iter;
	gpointer value;

	if (lf_server_bots_make_room(self->bots))
		return TRUE;
	g_hash_table_iter_init(&iter, self->peers);
	while (g_hash_table_iter_next(&iter, NULL, &value)) {
		if (((Peer *)value)->bot) {
			drop_peer(self, ((Peer *)value)->peer_id);
			return TRUE;
		}
	}
	return FALSE;
}

typedef struct {
	LfServer *server;     /* a strong reference while the worker works */
	guint32   peer_id;
	guint     generation;
} LoginData;

static void
login_finished(
	GObject      *source,
	GAsyncResult *result,
	gpointer      user_data
){
	LoginData *data;
	LfServer *self;
	g_autoptr(LfServerIdentity) identity = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(GError) local = NULL;
	g_autoptr(GVariant) profile = NULL;
	g_autofree gchar *display = NULL;
	g_autofree gchar *taken = NULL;
	gboolean renamed = FALSE;
	Peer *peer;
	guint count;

	data = (LoginData *)user_data;
	self = data->server;
	identity = lf_server_accounts_authenticate_finish(LF_SERVER_ACCOUNTS(source), result, &error);

	/* the connection may be gone, or another one may have its id */
	peer = (Peer *)g_hash_table_lookup(self->peers, GUINT_TO_POINTER(data->peer_id));
	if (peer == NULL || peer->generation != data->generation || peer->close_at_us != 0 ||
	    !self->running)
		goto out;
	peer->authenticating = FALSE;

	if (identity == NULL) {
		LfOnlineRefusal reason;

		reason = error->domain == LF_ONLINE_ERROR ? (LfOnlineRefusal)error->code
		                                          : LF_ONLINE_REFUSAL_SERVER_ERROR;
		server_refuse(self, peer, reason, error->message);
		goto out;
	}

	/* one seat per account, and the realm's capacity; U17.3: a bot gives
	 * its seat to a player when the realm is full */
	if (!lrg_mmo_realm_login(self->realm, peer->peer_id, lf_server_identity_get_account(identity),
	                         g_get_monotonic_time(), &local) &&
	    (!g_error_matches(local, G_IO_ERROR, G_IO_ERROR_NO_SPACE) ||
	     !yield_seat(self) ||
	     (g_clear_error(&local),
	      !lrg_mmo_realm_login(self->realm, peer->peer_id, lf_server_identity_get_account(identity),
	                           g_get_monotonic_time(), &local)))) {
		if (g_error_matches(local, G_IO_ERROR, G_IO_ERROR_NO_SPACE))
			server_refuse(self, peer, LF_ONLINE_REFUSAL_FULL, "the realm is full");
		else
			server_refuse(self, peer, LF_ONLINE_REFUSAL_ALREADY_ONLINE,
			              "this account is playing already");
		goto out;
	}

	/* the stored profile: name, role, where the player was */
	peer->created = g_get_real_time() / G_USEC_PER_SEC;
	if (!lf_server_identity_is_guest(identity)) {
		profile = lf_server_store_load_account(self->store, lf_server_identity_get_account(identity),
		                                       &local);
		if (profile == NULL && !g_error_matches(local, LF_ERROR, LF_ERROR_NOT_FOUND)) {
			lrg_mmo_realm_logout(self->realm, peer->peer_id);
			g_warning("online server: %s", local->message);
			server_refuse(self, peer, LF_ONLINE_REFUSAL_SERVER_ERROR,
			              "the player's record cannot be read");
			goto out;
		}
	}
	if (profile != NULL) {
		const gchar *stored_name;
		const gchar *role;
		gint64 created;

		if (g_variant_lookup(profile, "display-name", "&s", &stored_name) &&
		    lf_online_display_name_is_valid(stored_name))
			display = g_strdup(stored_name);
		if (g_variant_lookup(profile, "role", "&s", &role))
			peer->role = g_strdup(role);
		if (g_variant_lookup(profile, "created", "x", &created) && created > 0)
			peer->created = created;
	}
	if (display == NULL)
		display = g_strdup(lf_server_identity_get_display_name(identity));
	/* the gaps unit: one player per name on the realm */
	{
		gchar *unique;

		unique = unique_name(self, lf_server_identity_get_account(identity),
		                     lf_server_identity_is_guest(identity), display, &renamed);
		if (renamed)
			taken = g_steal_pointer(&display);
		g_free(display);
		display = unique;
	}
	peer->identity = lf_server_identity_new(lf_server_identity_get_account(identity), display,
	                                        lf_server_identity_get_token(identity),
	                                        lf_server_identity_get_expires(identity),
	                                        lf_server_identity_is_guest(identity));
	peer->entity_id = self->next_entity++;
	index_peer(self, peer);
	/* U16.2: a first log-in writes the record at once, so the friends,
	 * channels and mute of the account have a place from the start */
	if ((profile == NULL || renamed) && !lf_server_identity_is_guest(peer->identity))
		save_profile(self, peer);

	self->logins++;
	/* the peak counts players, not the realm's bots */
	count = lrg_mmo_realm_get_session_count(self->realm) - lrg_mmo_realm_get_local_count(self->realm);
	if (count > self->peak_players)
		self->peak_players = count;

	/* M16 (U16.5): the mod manifest first, so the client can refuse a
	 * server whose client mods it lacks before it is online */
	if (self->mods != NULL) {
		g_autoptr(GVariant) manifest = NULL;

		/* a full reference (not floating): borrowed by the encoder */
		manifest = lf_server_mods_build_manifest(self->mods);
		send_message(self, peer, LF_ONLINE_OPCODE_MODS, manifest);
	}
	send_message(self, peer, LF_ONLINE_OPCODE_WELCOME,
	             g_variant_new("(ussssssxbtu)", (guint32)LF_ONLINE_PROTOCOL_VERSION,
	                           LF_VERSION_STRING, self->realm_name, self->motd,
	                           lf_server_identity_get_account(peer->identity),
	                           lf_server_identity_get_display_name(peer->identity),
	                           lf_server_identity_get_token(peer->identity),
	                           lf_server_identity_get_expires(peer->identity),
	                           lf_server_identity_is_guest(peer->identity),
	                           peer->entity_id, (guint32)TICK_HZ));
	if (self->motd[0] != '\0')
		send_notice(self, peer, LF_ONLINE_NOTICE_MOTD, self->motd);
	if (renamed) {
		g_autofree gchar *why = NULL;

		why = g_strdup_printf(LF_TR("Another player holds the name %s on this realm: you are %s here."), taken,
		                      lf_server_identity_get_display_name(peer->identity));
		send_notice(self, peer, LF_ONLINE_NOTICE_INFO, why);
	}
	g_message("online server: %s joined as %s",
	          lf_server_identity_get_account(peer->identity),
	          lf_server_identity_get_display_name(peer->identity));
	/* U16.2: the roster, friends, channels and mute of the newcomer */
	lf_server_social_player_joined(self->social, lf_server_identity_get_account(peer->identity));
	g_signal_emit(self, signals[SIGNAL_PLAYER_JOINED], 0,
	              lf_server_identity_get_account(peer->identity),
	              lf_server_identity_get_display_name(peer->identity));

out:
	g_object_unref(data->server);
	g_free(data);
}

static void
handle_hello(
	LfServer *self,
	Peer     *peer,
	GVariant *payload
){
	g_autoptr(GError) local = NULL;
	guint32 protocol;
	const gchar *version;
	guint8 mode;
	const gchar *account;
	const gchar *secret;
	const gchar *display;
	const gchar *profile;
	LoginData *data;

	g_variant_get(payload, "(u&sy&s&s&s&s)", &protocol, &version, &mode, &account, &secret,
	              &display, &profile);
	(void)profile;

	/* the version notice: refused before any credential is looked at */
	if (protocol != LF_ONLINE_PROTOCOL_VERSION ||
	    !lf_online_versions_compatible(version, LF_VERSION_STRING)) {
		g_autofree gchar *notice = NULL;

		notice = lf_online_version_notice(version, protocol, LF_VERSION_STRING,
		                                  LF_ONLINE_PROTOCOL_VERSION);
		server_refuse(self, peer, LF_ONLINE_REFUSAL_VERSION, notice);
		return;
	}

	/* log-in attempts per address: password guessing is slow by design */
	if (!lrg_mmo_gate_admit(self->auth_gate, peer->origin, g_get_monotonic_time(), &local)) {
		server_refuse(self, peer, LF_ONLINE_REFUSAL_RATE_LIMITED,
		              "too many log-in attempts from this address: wait a minute");
		return;
	}

	peer->authenticating = TRUE;
	data = g_new0(LoginData, 1);
	data->server = (LfServer *)g_object_ref(self);
	data->peer_id = peer->peer_id;
	data->generation = peer->generation;
	lf_server_accounts_authenticate_async(self->accounts, (LfOnlineMode)mode, account, secret,
	                                      display, NULL, login_finished, data);
}

/* ------------------------------------------------------------------ */
/* Playing                                                            */

static void
publish_body(
	LfServer *self,
	Peer     *peer
){
	g_autoptr(GBytes) state = NULL;
	g_autoptr(GError) error = NULL;
	gdouble at[3];

	if (peer->room == NULL)
		return;
	/* G1: outside, the body is published in the overworld zone (interest crosses pixels) */
	lf_online_room_to_overworld(peer->room, peer->pos, at);
	state = lf_online_entity_state_new(LF_ONLINE_ENTITY_PLAYER,
	                                   lf_server_identity_get_display_name(peer->identity),
	                                   peer->yaw,
	                                   peer->flags | (peer->bot ? LF_ONLINE_PLAYER_FLAG_BOT : 0));
	if (!lrg_mmo_replicator_upsert(self->replicator, peer->entity_id,
	                               lf_online_room_replication_zone(peer->room), at[0], at[1], at[2],
	                               state, &error))
		g_warning("online server: body of %s: %s",
		          lf_server_identity_get_account(peer->identity), error->message);
}

/*
 * may_enter:
 * The M19 integration's one chain of room guards, asked before a room
 * opens for @peer: U19.1's finder instances admit their group only (a
 * room the player is in already is not asked again); U19.2's match rooms
 * are their players' alone.  U19.3's planes and U19.4's wings have no
 * guard of their own (their tags plan nothing once closed).  FALSE with
 * @error's message for the player.
 */
static gboolean
may_enter(
	LfServer     *self,
	Peer         *peer,
	const gchar  *key,
	GError      **error
){
	const gchar *account;
	const gchar *why;

	account = lf_server_identity_get_account(peer->identity);
	if (g_strcmp0(peer->room, key) != 0 && !lf_server_finder_admit(self->finder, account, key, error))
		return FALSE;
	if (!lf_server_pvp_may_enter(self->pvp, account, key, &why)) {
		g_set_error_literal(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, why);
		return FALSE;
	}
	return TRUE;
}

/*
 * near_border:
 * G1: whether @pos (in its pixel's frame) stands within BORDER_REACH of
 * the edge it shares with the neighbour @offset away (-S, 0 or S on X
 * and Z: the old frame's origin seen from the new one): the pixel runs
 * east (+X) and north (-Z) from its frame, the neighbour east at X = S,
 * west at X = 0, south (the next row) at Z = 0, north at Z = -S.
 */
static gboolean
near_border(
	const gdouble *pos,
	const gdouble *offset
){
	gdouble size;

	size = (gdouble)LF_TERRAIN_SIZE;
	/* the offset is from the old frame to the new: east of the old pixel is -S */
	if (offset[0] < 0.0 && size - pos[0] > BORDER_REACH)
		return FALSE;
	if (offset[0] > 0.0 && pos[0] > BORDER_REACH)
		return FALSE;
	if (offset[2] < 0.0 && -pos[2] > BORDER_REACH)
		return FALSE;
	if (offset[2] > 0.0 && pos[2] + size > BORDER_REACH)
		return FALSE;
	return TRUE;
}

static void
handle_enter(
	LfServer *self,
	Peer     *peer,
	GVariant *payload
){
	g_autoptr(GError) error = NULL;
	g_autofree gchar *previous = NULL;
	guint64 sequence;
	const gchar *key;
	gdouble x;
	gdouble y;
	gdouble z;
	gdouble yaw;
	gdouble previous_pos[3];
	gboolean journey;
	LfServerRoom *room;

	g_variant_get(payload, "(t&sdddd)", &sequence, &key, &x, &y, &z, &yaw);
	/* inputs and arrivals share one sequence: an old arrival is stale */
	if (sequence <= peer->last_input)
		return;
	peer->last_input = sequence;

	/* M19: who may come into the room at all (one chain of guards) */
	if (!may_enter(self, peer, key, &error)) {
		send_notice(self, peer, LF_ONLINE_NOTICE_WARNING, error->message);
		return;
	}
	room = open_room(self, key, &error);
	if (room == NULL) {
		send_notice(self, peer, LF_ONLINE_NOTICE_WARNING, error->message);
		return;
	}
	if (!lrg_mmo_realm_enter_zone(self->realm, peer->peer_id, key, &error)) {
		send_notice(self, peer, LF_ONLINE_NOTICE_WARNING,
		            g_error_matches(error, G_IO_ERROR, G_IO_ERROR_NO_SPACE)
		            ? "that place is full; you are alone there" : "you cannot enter that place");
		/* stays in its old room, or roomless */
		return;
	}
	previous = g_strdup(peer->room);
	memcpy(previous_pos, peer->pos, sizeof(previous_pos));
	if (g_strcmp0(peer->room, key) != 0) {
		leave_room(self, peer);
		g_free(peer->room);
		peer->room = g_strdup(key);
		room->players++;
		lf_server_finder_entered(self->finder, lf_server_identity_get_account(peer->identity), key);
	}
	journey = lf_server_world_take_arrival(self->world, lf_server_identity_get_account(peer->identity), key);
	/*
	 * A new space starts where the client arrived: its spawn is its input.
	 * G1 (U16.1): walking into a neighbouring pixel is no new space: the
	 * frames are fixed, so from near the shared border the arrival must
	 * lie where the body was (within one input's reach); a farther one
	 * keeps the body's own place.  A journey the realm decided to that
	 * pixel arrives where the game puts it, and so does an arrival from
	 * deep inside the old pixel (a spell's teleport: the realm cannot
	 * tell one from a walk there, but nobody walked).
	 */
	{
		gdouble offset[3];

		if (previous != NULL && g_strcmp0(previous, key) != 0 &&
		    lf_online_room_frame_offset(previous, key, offset) &&
		    fabs(offset[0]) <= (gdouble)LF_TERRAIN_SIZE && fabs(offset[2]) <= (gdouble)LF_TERRAIN_SIZE &&
		    !journey && near_border(previous_pos, offset)) {
			gdouble was[3];
			gdouble allowed;
			gdouble dt;

			was[0] = previous_pos[0] + offset[0];
			was[1] = previous_pos[1] + offset[1];
			was[2] = previous_pos[2] + offset[2];
			dt = (gdouble)(g_get_monotonic_time() - peer->last_input_us) / (gdouble)G_USEC_PER_SEC;
			allowed = lf_server_config_get_max_speed(self->config) * CLAMP(dt, 0.05, 0.5) * 1.25 + 0.25;
			if (sqrt((x - was[0]) * (x - was[0]) + (y - was[1]) * (y - was[1]) + (z - was[2]) * (z - was[2])) >
			    allowed) {
				x = was[0];
				y = was[1];
				z = was[2];
				self->clamped++;
			}
		}
	}
	/* G1 (U16.1): through a door, or at a journey's end, the realm's plan places it */
	{
		gdouble at[3];

		at[0] = x;
		at[1] = y;
		at[2] = z;
		if (g_strcmp0(previous, key) != 0 &&
		    lf_server_world_settle_arrival(self->world, previous, key, journey, at)) {
			x = at[0];
			y = at[1];
			z = at[2];
			self->clamped++;
		}
	}
	peer->pos[0] = x;
	peer->pos[1] = y;
	peer->pos[2] = z;
	peer->yaw = yaw;
	peer->last_input_us = g_get_monotonic_time();
	publish_body(self, peer);
	lrg_mmo_replicator_set_focus(self->replicator, peer->peer_id, peer->entity_id);
	/* U19.2: the wild zone, a match's arrival (or leaving it) */
	lf_server_pvp_entered(self->pvp, lf_server_identity_get_account(peer->identity), key);
}

static void
handle_input(
	LfServer *self,
	Peer     *peer,
	GVariant *payload
){
	guint64 sequence;
	gdouble d[3];
	gdouble yaw;
	gdouble length;
	gdouble allowed;
	gdouble dt;
	gint64 now;

	g_variant_get(payload, "(tdddd)", &sequence, &d[0], &d[1], &d[2], &yaw);
	if (peer->room == NULL || sequence <= peer->last_input)
		return;

	/* the body moves at most max-speed since the last input (plus slack
	 * for jitter); faster input is shortened and the client corrected */
	now = g_get_monotonic_time();
	dt = (gdouble)(now - peer->last_input_us) / (gdouble)G_USEC_PER_SEC;
	dt = CLAMP(dt, 0.05, 0.5);
	allowed = lf_server_config_get_max_speed(self->config) * dt * 1.25 + 0.25;
	length = sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
	if (length > allowed) {
		gdouble scale;

		scale = allowed / length;
		d[0] *= scale;
		d[1] *= scale;
		d[2] *= scale;
		self->clamped++;
	}
	/*
	 * G1 (U16.1): where the realm runs the room the step must agree with
	 * its walk data (no wall, no shut door, not under the ground); a
	 * refused step leaves the body where it was and the client is
	 * corrected.  The realm's data can differ from the game's (a moving
	 * platform stands still on the server): after STEP_REFUSALS refusals
	 * in a row the client's way is taken, so nobody is held in place.
	 */
	{
		gdouble to[3];

		to[0] = peer->pos[0] + d[0];
		to[1] = peer->pos[1] + d[1];
		to[2] = peer->pos[2] + d[2];
		if (!lf_server_world_check_step(self->world, peer->room, peer->pos, to) &&
		    peer->refused_steps < STEP_REFUSALS) {
			peer->refused_steps++;
			self->clamped++;
			d[0] = 0.0;
			d[1] = 0.0;
			d[2] = 0.0;
		} else {
			peer->refused_steps = 0;
		}
	}
	peer->pos[0] += d[0];
	peer->pos[1] += d[1];
	peer->pos[2] += d[2];
	peer->yaw = fmod(yaw, 360.0);
	peer->last_input = sequence;
	peer->last_input_us = now;
	publish_body(self, peer);
}

static void
handle_ack(
	LfServer *self,
	Peer     *peer,
	GVariant *payload
){
	g_autoptr(GError) error = NULL;
	guint64 sequence;

	g_variant_get(payload, "(t)", &sequence);
	if (peer->pending_page == 0 || sequence != peer->pending_page)
		return;
	if (lrg_mmo_replicator_acknowledge(self->replicator, peer->peer_id, sequence, &error))
		peer->pending_page = 0;
}

/* M16 (U16.5): a player's slash command for the server's mods */
static void
handle_command(
	LfServer *self,
	Peer     *peer,
	GVariant *payload
){
	g_autofree gchar *output = NULL;
	g_autoptr(GError) error = NULL;
	const gchar *line;
	const gchar *text;
	guint64 id;
	gboolean ok;

	g_variant_get(payload, "(t&s)", &id, &line);
	ok = self->mods != NULL &&
	     lf_server_mods_run_command(self->mods, lf_server_identity_get_account(peer->identity),
	                                line, &output, &error);
	if (!ok && error == NULL)
		g_set_error(&error, LF_ERROR, LF_ERROR_NOT_FOUND, "this server has no such command");
	text = ok ? (output != NULL ? output : "") : error->message;
	/* the answer is cut to the wire's limit, at a character */
	if (strlen(text) > LF_ONLINE_MAX_TEXT || !g_utf8_validate(text, -1, NULL)) {
		g_autofree gchar *valid = NULL;
		gchar *end;

		valid = g_utf8_make_valid(text, -1);
		if (strlen(valid) > LF_ONLINE_MAX_TEXT) {
			end = g_utf8_find_prev_char(valid, valid + LF_ONLINE_MAX_TEXT);
			if (end != NULL)
				*end = '\0';
		}
		send_message(self, peer, LF_ONLINE_OPCODE_COMMAND_RESULT,
		             g_variant_new("(tbs)", id, ok, valid));
		return;
	}
	send_message(self, peer, LF_ONLINE_OPCODE_COMMAND_RESULT, g_variant_new("(tbs)", id, ok, text));
}

/* M16 (U16.5): a server-authoritative rule (a formula hook of the mods) */
static void
handle_rule(
	LfServer *self,
	Peer     *peer,
	GVariant *payload
){
	g_autoptr(GVariant) fields = NULL;
	g_autoptr(GVariant) value = NULL;
	g_autoptr(GError) error = NULL;
	const gchar *hook;
	guint64 id;

	g_variant_get(payload, "(t&s@a{sv})", &id, &hook, &fields);
	if (self->mods == NULL ||
	    !lf_server_mods_evaluate_rule(self->mods, hook, fields, &value, &error)) {
		/* not decided here: the client keeps its own value */
		send_message(self, peer, LF_ONLINE_OPCODE_RULE_RESULT,
		             g_variant_new("(tbv)", id, FALSE, g_variant_new_int64(0)));
		return;
	}
	send_message(self, peer, LF_ONLINE_OPCODE_RULE_RESULT, g_variant_new("(tbv)", id, TRUE, value));
}

static void
on_message(
	LrgNetServer  *net,
	guint32        peer_id,
	LrgNetMessage *message,
	gpointer       user_data
){
	LfServer *self;
	g_autoptr(GVariant) payload = NULL;
	g_autoptr(GError) error = NULL;
	GBytes *frame;
	Peer *peer;
	guint opcode;
	guint64 sequence;

	(void)net;
	self = LF_SERVER(user_data);
	peer = (Peer *)g_hash_table_lookup(self->peers, GUINT_TO_POINTER(peer_id));
	if (peer == NULL || peer->close_at_us != 0)
		return;
	if (lrg_net_message_get_message_type(message) != LRG_NET_MESSAGE_TYPE_DATA)
		return;
	frame = lrg_net_message_get_payload(message);
	if (frame == NULL) {
		server_refuse(self, peer, LF_ONLINE_REFUSAL_PROTOCOL, "empty message");
		return;
	}

	payload = lf_online_decode(frame, TRUE, &opcode, &sequence, &error);
	if (payload == NULL) {
		/* never act on, or keep talking to, a malformed sender */
		server_refuse(self, peer, LF_ONLINE_REFUSAL_PROTOCOL, error->message);
		return;
	}

	/* --- before the welcome: one hello, nothing else --- */
	if (peer->identity == NULL) {
		if (opcode != LF_ONLINE_OPCODE_HELLO || peer->authenticating ||
		    sequence <= peer->pre_auth_sequence) {
			server_refuse(self, peer, LF_ONLINE_REFUSAL_PROTOCOL,
			              "log in first, with one hello");
			return;
		}
		peer->pre_auth_sequence = sequence;
		handle_hello(self, peer, payload);
		return;
	}

	/* --- playing: sequence, idle deadline and token bucket --- */
	if (opcode == LF_ONLINE_OPCODE_HELLO) {
		server_refuse(self, peer, LF_ONLINE_REFUSAL_PROTOCOL, "already logged in");
		return;
	}
	if (!lrg_mmo_realm_accept_command(self->realm, peer_id, sequence, g_get_monotonic_time(),
	                                  &error)) {
		self->dropped++;
		peer->strikes++;
		if (g_error_matches(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT) ||
		    peer->strikes > lf_server_config_get_flood_strikes(self->config))
			server_refuse(self, peer, LF_ONLINE_REFUSAL_RATE_LIMITED,
			              "too many messages: slow down");
		return;
	}
	/* strikes fade with good behaviour: a burst now and then is no flood */
	if (peer->strikes > 0)
		peer->strikes--;

	/* U16.2: chat, emotes, dice, friends, channels, reports, staff */
	if (lf_server_social_handles(opcode)) {
		lf_server_social_handle(self->social, lf_server_identity_get_account(peer->identity),
		                        opcode, payload);
		return;
	}

	switch ((LfOnlineOpcode)opcode) {
	case LF_ONLINE_OPCODE_ENTER:
		handle_enter(self, peer, payload);
		break;
	case LF_ONLINE_OPCODE_INPUT:
		handle_input(self, peer, payload);
		break;
	case LF_ONLINE_OPCODE_ACK:
		handle_ack(self, peer, payload);
		break;
	case LF_ONLINE_OPCODE_PING: {
		gint64 client_time;

		g_variant_get(payload, "(x)", &client_time);
		send_message(self, peer, LF_ONLINE_OPCODE_PONG,
		             g_variant_new("(xx)", client_time, g_get_real_time()));
		break;
	}
	case LF_ONLINE_OPCODE_BYE:
		/* an orderly logout ends the session token too */
		lf_server_accounts_revoke(self->accounts, lf_server_identity_get_token(peer->identity));
		peer->close_at_us = g_get_monotonic_time() + CLOSE_GRACE_US;
		break;
	/* M16 (U16.5): server-side mods */
	case LF_ONLINE_OPCODE_COMMAND:
		handle_command(self, peer, payload);
		break;
	case LF_ONLINE_OPCODE_RULE:
		handle_rule(self, peer, payload);
		break;
	/* the gaps unit: the room state's datagram channel */
	case LF_ONLINE_OPCODE_DATAGRAM_REQUEST:
		handle_datagram_request(self, peer, payload);
		break;
	case LF_ONLINE_OPCODE_DATAGRAM_STATUS:
		handle_datagram_status(self, peer, payload);
		break;
	case LF_ONLINE_OPCODE_TRADE:
	case LF_ONLINE_OPCODE_MARKET:
		/* M18: the market answers (or refuses) every one of them */
		if (self->market != NULL)
			lf_server_market_handle(self->market, lf_server_identity_get_account(peer->identity),
			                        opcode, payload);
		break;
	case LF_ONLINE_OPCODE_CRAFT:
		/* M18 (U18.2): professions and crafting orders */
		if (self->crafting != NULL)
			lf_server_crafting_handle(self->crafting, lf_server_identity_get_account(peer->identity), payload);
		break;
	case LF_ONLINE_OPCODE_ESTATE:
		/* M18: the estate answers (or refuses) every one of them */
		if (self->estate != NULL)
			lf_server_estate_handle(self->estate, lf_server_identity_get_account(peer->identity),
			                        payload);
		break;
	case LF_ONLINE_OPCODE_HELLO:
	case LF_ONLINE_OPCODE_WELCOME:
	case LF_ONLINE_OPCODE_REFUSE:
	case LF_ONLINE_OPCODE_STATE:
	case LF_ONLINE_OPCODE_PONG:
	case LF_ONLINE_OPCODE_NOTICE:
	case LF_ONLINE_OPCODE_MODS:
	case LF_ONLINE_OPCODE_RULE_RESULT:
	case LF_ONLINE_OPCODE_COMMAND_RESULT:
	case LF_ONLINE_OPCODE_TRADE_STATE:
	case LF_ONLINE_OPCODE_MARKET_REPLY:
	case LF_ONLINE_OPCODE_CRAFT_REPLY:
	case LF_ONLINE_OPCODE_ESTATE_REPLY:
	default:
		/* U16.4: what a player targets, for its group's /assist */
		if (opcode == LF_ONLINE_OPCODE_TARGET) {
			lf_server_relay_target(self, lf_server_identity_get_account(peer->identity), payload);
			break;
		}
		/* tab targeting: what a player targets by id, for its room */
		if (opcode == LF_ONLINE_OPCODE_TARGET_UNIT) {
			lf_server_relay_unit_target(self, lf_server_identity_get_account(peer->identity), payload);
			break;
		}
		/* U19.1: the group finder */
		if (lf_server_finder_handle(self->finder, lf_server_identity_get_account(peer->identity),
		                            opcode, payload))
			break;
		/* U19.2: player against player */
		if (lf_server_pvp_handle(self->pvp, lf_server_identity_get_account(peer->identity),
		                         opcode, payload))
			break;
		/* M19: a player's question about the realm's raids */
		if (lf_server_raids_handle(self->raids, lf_server_identity_get_account(peer->identity),
		                           opcode, payload))
			break;
		/* M19 (U19.4): the big content's action */
		if (lf_server_content_handle(self->content, lf_server_identity_get_account(peer->identity),
		                             opcode, payload))
			break;
		/* U17.3: a player's request for bots */
		if (lf_server_bots_handle(self->bots, lf_server_identity_get_account(peer->identity),
		                          opcode, payload))
			break;
		/* U17.1: the shared world (and the loot of its server-run rooms) */
		if (lf_server_world_handle(self->world, lf_server_identity_get_account(peer->identity),
		                           opcode, payload))
			break;
		/* U16.3: the group messages */
		if (lf_server_groups_handle(self->groups, lf_server_identity_get_account(peer->identity),
		                            opcode, payload))
			break;
		server_refuse(self, peer, LF_ONLINE_REFUSAL_PROTOCOL, "unexpected message");
		break;
	}
}

static void
on_peer_connected(
	LrgNetServer *net,
	LrgNetPeer   *net_peer,
	gpointer      user_data
){
	LfServer *self;
	Peer *peer;

	(void)net;
	self = LF_SERVER(user_data);
	peer = g_new0(Peer, 1);
	peer->peer_id = lrg_net_peer_get_peer_id(net_peer);
	peer->origin = g_strdup(lrg_net_peer_get_address(net_peer) != NULL
	                        ? lrg_net_peer_get_address(net_peer) : "unknown");
	peer->connected_us = g_get_monotonic_time();
	peer->generation = ++self->generation;
	g_hash_table_replace(self->peers, GUINT_TO_POINTER(peer->peer_id), peer);
}

static void
on_peer_disconnected(
	LrgNetServer *net,
	guint32       peer_id,
	const gchar  *reason,
	gpointer      user_data
){
	(void)net;
	(void)reason;
	drop_peer(LF_SERVER(user_data), peer_id);
}

/* the realm logged an idle player out */
static void
on_session_ended(
	LrgMmoRealm *realm,
	guint        peer_id,
	gpointer     user_data
){
	LfServer *self;
	Peer *peer;

	(void)realm;
	self = LF_SERVER(user_data);
	peer = (Peer *)g_hash_table_lookup(self->peers, GUINT_TO_POINTER(peer_id));
	if (peer != NULL && peer->identity != NULL && peer->close_at_us == 0)
		server_refuse(self, peer, LF_ONLINE_REFUSAL_TIMEOUT, "idle for too long");
}

/* ------------------------------------------------------------------ */
/* The tick                                                           */

static gboolean
page_is_empty(GVariant *page)
{
	g_autoptr(GVariant) updates = NULL;
	g_autoptr(GVariant) removed = NULL;

	updates = g_variant_get_child_value(page, 1);
	removed = g_variant_get_child_value(page, 2);
	return g_variant_n_children(updates) == 0 && g_variant_n_children(removed) == 0;
}

/* ------------------------------------------------------------------ */
/* The gaps unit: the room state's datagram channel                   */

/*
 * datagram_credentials:
 * The server's DTLS certificate (LF_ONLINE_DATAGRAM_IDENTITY, two days,
 * issued again after one) in its private directory under the state
 * directory (writable under --sandbox).  FALSE when it cannot be made.
 */
static gboolean
datagram_credentials(
	LfServer  *self,
	GError   **error
){
	g_autofree gchar *certificate = NULL;
	g_autofree gchar *key = NULL;
	g_autofree gchar *cert_pem = NULL;
	g_autofree gchar *key_pem = NULL;
	g_autofree gchar *state = NULL;
	gint64 expires;
	gint64 now;

	now = g_get_real_time() / G_USEC_PER_SEC;
	if (self->datagram_cert_pem != NULL && now < self->datagram_renew)
		return TRUE;
	if (self->datagram_dir == NULL) {
		state = lf_sandbox_get_server_state_dir(self);
		self->datagram_dir = g_build_filename(state, "datagram", NULL);
		if (g_mkdir_with_parents(self->datagram_dir, 0700) != 0) {
			g_set_error(error, LF_ERROR, LF_ERROR_IO, "%s: cannot be made", self->datagram_dir);
			g_clear_pointer(&self->datagram_dir, g_free);
			return FALSE;
		}
		g_chmod(self->datagram_dir, 0700);
	}
	if (!lf_online_tls_issue(LF_ONLINE_DATAGRAM_IDENTITY, 2u * 86400u, TRUE, &cert_pem, &key_pem, &expires,
	                         error))
		return FALSE;
	self->datagram_serial++;
	certificate = g_strdup_printf("%s/server-%u-%d.pem", self->datagram_dir, self->datagram_serial, (gint)getpid());
	key = g_strdup_printf("%s/server-%u-%d.key", self->datagram_dir, self->datagram_serial, (gint)getpid());
	g_unlink(certificate);
	g_unlink(key);
	if (!lf_online_tls_write_private(certificate, cert_pem, error) ||
	    !lf_online_tls_write_private(key, key_pem, error)) {
		memset(key_pem, 0, strlen(key_pem));
		g_unlink(certificate);
		return FALSE;
	}
	memset(key_pem, 0, strlen(key_pem));
	/* the old pair: channels already open keep what OpenSSL read */
	if (self->datagram_cert != NULL)
		g_unlink(self->datagram_cert);
	if (self->datagram_key != NULL)
		g_unlink(self->datagram_key);
	g_free(self->datagram_cert);
	self->datagram_cert = g_steal_pointer(&certificate);
	g_free(self->datagram_key);
	self->datagram_key = g_steal_pointer(&key);
	g_free(self->datagram_cert_pem);
	self->datagram_cert_pem = g_steal_pointer(&cert_pem);
	self->datagram_renew = expires - 86400;
	return TRUE;
}

static void
datagram_refuse(
	LfServer *self,
	Peer     *peer
){
	send_message(self, peer, LF_ONLINE_OPCODE_DATAGRAM_OFFER,
	             g_variant_new("(qssssxy)", (guint16)0, "", "", "", "", (gint64)0, (guint8)0));
}

/* a logged-in player asks for the channel (or gives it up) */
static void
handle_datagram_request(
	LfServer *self,
	Peer     *peer,
	GVariant *payload
){
	g_autoptr(GError) error = NULL;
	g_autofree gchar *cert_pem = NULL;
	g_autofree gchar *key_pem = NULL;
	const gchar *account;
	gboolean wanted;
	gboolean enabled;
	gint64 expires;

	g_variant_get(payload, "(b)", &wanted);
	/* a channel given up (or asked for again) counts as a fall back */
	if (peer->datagram != NULL)
		self->datagram_stats.fallbacks++;
	g_clear_pointer(&peer->datagram, lf_datagram_end_free);
	peer->datagram_up = FALSE;
	if (!wanted)
		return;
	g_object_get(self->config, "datagrams", &enabled, NULL);
	account = lf_server_identity_get_account(peer->identity);
	if (!enabled || peer->bot || !datagram_credentials(self, &error)) {
		if (error != NULL)
			g_warning("online server: no datagram channel: %s", error->message);
		self->datagram_stats.refused++;
		datagram_refuse(self, peer);
		return;
	}
	/*
	 * issued for this session alone: the account as its name, a day's
	 * life, and the server end's only trust anchor (no other client can
	 * finish this channel's handshake); the client gets the key over the
	 * TLS stream that already authenticated it
	 */
	if (!lf_online_tls_issue(account, LF_DATAGRAM_CERT_SECONDS, FALSE, &cert_pem, &key_pem, &expires, &error) ||
	    (peer->datagram = lf_datagram_end_new_server(lf_server_config_get_bind(self->config), self->datagram_dir,
	                                                 self->datagram_cert, self->datagram_key, cert_pem,
	                                                 &error)) == NULL) {
		g_warning("online server: no datagram channel for %s: %s", account, error->message);
		if (key_pem != NULL)
			memset(key_pem, 0, strlen(key_pem));
		self->datagram_stats.refused++;
		datagram_refuse(self, peer);
		return;
	}
	self->datagram_stats.offered++;
	send_message(self, peer, LF_ONLINE_OPCODE_DATAGRAM_OFFER,
	             g_variant_new("(qssssxy)", lf_datagram_end_get_port(peer->datagram), LF_ONLINE_DATAGRAM_IDENTITY,
	                           self->datagram_cert_pem, cert_pem, key_pem, expires,
	                           lf_datagram_end_get_family(peer->datagram)));
	memset(key_pem, 0, strlen(key_pem));
}

/* the client's end is up, or gone: the state goes over TLS again */
static void
handle_datagram_status(
	LfServer *self,
	Peer     *peer,
	GVariant *payload
){
	const gchar *why;
	guint32 status;

	g_variant_get(payload, "(u&s)", &status, &why);
	if (status == 1 && peer->datagram != NULL) {
		peer->datagram_up = TRUE;
		return;
	}
	if (peer->datagram != NULL) {
		g_debug("online server: %s gave the datagram channel up: %s",
		        lf_server_identity_get_account(peer->identity), why);
		self->datagram_stats.fallbacks++;
	}
	g_clear_pointer(&peer->datagram, lf_datagram_end_free);
	peer->datagram_up = FALSE;
}

/*
 * send_datagram_state:
 * The state over the datagram channel when both ends are up and its
 * frame fits LF_ONLINE_DATAGRAM_MAX; FALSE: send it over TLS (a blocked
 * send, a larger page).  The frame takes the stream's next sequence, so
 * the client orders both kinds alike.
 */
static gboolean
send_datagram_state(
	LfServer *self,
	Peer     *peer,
	GVariant *state
){
	g_autoptr(GBytes) frame = NULL;
	g_autoptr(GError) error = NULL;

	if (peer->datagram == NULL || !peer->datagram_up ||
	    lf_datagram_end_get_state(peer->datagram) != LF_DATAGRAM_UP)
		return FALSE;
	frame = lf_online_encode(LF_ONLINE_OPCODE_STATE, peer->out_sequence + 1, state, &error);
	if (frame == NULL)
		return FALSE;
	if (g_bytes_get_size(frame) > LF_ONLINE_DATAGRAM_MAX) {
		self->datagram_stats.too_large++;
		return FALSE;
	}
	if (!lf_datagram_end_send(peer->datagram, frame))
		return FALSE;
	peer->out_sequence++;
	self->datagram_stats.states++;
	self->datagram_stats.bytes += g_bytes_get_size(frame);
	return TRUE;
}

/* every pass: handshakes, keep-alives read, silent and failed channels dropped */
static void
datagrams_iterate(
	LfServer *self,
	gint64    now
){
	GHashTableIter iter;
	gpointer value;

	g_hash_table_iter_init(&iter, self->peers);
	while (g_hash_table_iter_next(&iter, NULL, &value)) {
		g_autoptr(GError) error = NULL;
		Peer *peer;
		LfDatagramState state;
		gboolean was_pending;

		peer = (Peer *)value;
		if (peer->datagram == NULL)
			continue;
		was_pending = lf_datagram_end_get_state(peer->datagram) == LF_DATAGRAM_PENDING;
		state = lf_datagram_end_advance(peer->datagram, &error);
		if (state == LF_DATAGRAM_UP) {
			GBytes *bytes;
			gint64 heard;

			if (was_pending) {
				self->datagram_stats.up++;
				self->datagram_stats.handshake_us += (guint64)lf_datagram_end_get_handshake_us(peer->datagram);
				g_message("online server: %s's datagram channel is up (%" G_GINT64_FORMAT " ms)",
				          lf_server_identity_get_account(peer->identity),
				          lf_datagram_end_get_handshake_us(peer->datagram) / 1000);
			}
			/* what the client sends is only its keep-alive: read and dropped */
			while ((bytes = lf_datagram_end_receive(peer->datagram)) != NULL)
				g_bytes_unref(bytes);
			heard = lf_datagram_end_get_last_receive_us(peer->datagram);
			if (lf_datagram_end_get_state(peer->datagram) == LF_DATAGRAM_UP &&
			    (heard != 0 ? now - heard : 0) <= LF_DATAGRAM_SILENT_US)
				continue;
			g_set_error_literal(&error, LF_ERROR, LF_ERROR_IO, "the client fell silent");
		}
		if (state == LF_DATAGRAM_PENDING)
			continue;
		g_debug("online server: datagram channel of %s closed: %s",
		        lf_server_identity_get_account(peer->identity), error != NULL ? error->message : "");
		self->datagram_stats.fallbacks++;
		g_clear_pointer(&peer->datagram, lf_datagram_end_free);
		peer->datagram_up = FALSE;
		datagram_refuse(self, peer);
	}
}

void
lf_server_get_datagram_stats(
	LfServer              *self,
	LfServerDatagramStats *stats
){
	g_return_if_fail(LF_IS_SERVER(self));
	g_return_if_fail(stats != NULL);
	*stats = self->datagram_stats;
}

static void
send_state(
	LfServer *self,
	Peer     *peer,
	gint64    now
){
	g_autoptr(GVariant) page = NULL;
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GError) error = NULL;
	gboolean more;
	gboolean send_page;

	if (peer->room == NULL)
		return;

	/* a page: when the last one was acknowledged, or again after a while */
	send_page = FALSE;
	if (peer->pending_page == 0 || now - peer->pending_sent_us >= PAGE_RESEND_US) {
		guint budget;
		gdouble at[3];

		more = FALSE;
		/* the gaps unit: over the datagram channel a page fits one datagram
		 * (the rest follows in the next ticks' pages, as with a small budget) */
		budget = lf_server_config_get_page_budget(self->config);
		if (peer->datagram != NULL && peer->datagram_up)
			budget = MIN(budget, (guint)LF_DATAGRAM_PAGE_BUDGET);
		/* G1: outside, the viewer looks round the overworld zone (its neighbours' pixels too);
		 * the page's positions are in the overworld frame, which the client converts */
		lf_online_room_to_overworld(peer->room, peer->pos, at);
		page = lrg_mmo_replicator_build_page(self->replicator, peer->peer_id,
		                                     lf_online_room_replication_zone(peer->room),
		                                     at[0], at[1], at[2],
		                                     lf_server_config_get_interest_radius(self->config),
		                                     budget, &more, &error);
		if (page == NULL) {
			g_debug("online server: page for %u: %s", peer->peer_id, error->message);
		} else {
			guint64 sequence;

			g_variant_get_child(page, 0, "t", &sequence);
			if (page_is_empty(page)) {
				/* nothing for the client to apply: settle it here */
				lrg_mmo_replicator_acknowledge(self->replicator, peer->peer_id, sequence, NULL);
				g_clear_pointer(&page, g_variant_unref);
			} else {
				peer->pending_page = sequence;
				peer->pending_sent_us = now;
				send_page = TRUE;
			}
		}
	}

	if (!send_page && peer->sent_ack == peer->last_input &&
	    now - peer->last_state_us < STATE_KEEPALIVE_US)
		return;
	state = g_variant_ref_sink(g_variant_new("(tddds@m" "(ta(ttddday)at)" ")", peer->last_input,
	                                         peer->pos[0], peer->pos[1], peer->pos[2], peer->room,
	                                         g_variant_new_maybe(G_VARIANT_TYPE("(ta(ttddday)at)"),
	                                                             send_page ? page : NULL)));
	/* the gaps unit: over the datagram channel when it is up and the state fits */
	/* "state" is not floating: the senders sink (ref) and drop their own ref */
	if (!send_datagram_state(self, peer, state))
		send_message(self, peer, LF_ONLINE_OPCODE_STATE, state);
	peer->sent_ack = peer->last_input;
	peer->last_state_us = now;
}

static void
on_tick(
	LrgMmoRealm *realm,
	guint64      number,
	gdouble      step,
	gpointer     user_data
){
	LfServer *self;
	GHashTableIter iter;
	gpointer value;
	gint64 now;

	(void)realm;
	self = LF_SERVER(user_data);
	self->tick = number;
	/* M16 (U16.5): the mods' ticks first, so what they publish goes out now */
	if (self->mods != NULL)
		lf_server_mods_tick(self->mods, number, step);
	now = g_get_monotonic_time();
	g_hash_table_iter_init(&iter, self->peers);
	while (g_hash_table_iter_next(&iter, NULL, &value)) {
		Peer *peer;

		peer = (Peer *)value;
		if (peer->identity != NULL && peer->close_at_us == 0 && !peer->bot)
			send_state(self, peer, now);
	}
	lf_server_groups_tick(self->groups);
	lf_server_world_tick(self->world, step);
	/* U17.3: the bots think on the room the world just ran */
	lf_server_bots_tick(self->bots, step);
	/* U19.1: queues, proposals and instances */
	lf_server_finder_tick(self->finder);
	/* U19.2: duels, queues and matches */
	lf_server_pvp_tick(self->pvp, step);
	/* M19: the raids fight over the rooms the world just ran */
	lf_server_raids_tick(self->raids, step);
	/* M19 (U19.4): the serpent's strikes, the runs' time */
	lf_server_content_tick(self->content, step);
}

/* closes connections whose refusal had its grace, and slow hellos */
static void
reap_peers(
	LfServer *self,
	gint64    now
){
	GHashTableIter iter;
	gpointer value;
	g_autoptr(GArray) closing = NULL;
	gint64 hello_us;
	guint i;

	hello_us = (gint64)lf_server_config_get_hello_timeout(self->config) * G_USEC_PER_SEC;
	closing = g_array_new(FALSE, FALSE, sizeof(guint32));
	g_hash_table_iter_init(&iter, self->peers);
	while (g_hash_table_iter_next(&iter, NULL, &value)) {
		Peer *peer;

		peer = (Peer *)value;
		if (peer->close_at_us == 0 && peer->identity == NULL && !peer->authenticating &&
		    now - peer->connected_us > hello_us)
			server_refuse(self, peer, LF_ONLINE_REFUSAL_TIMEOUT, "no log-in in time");
		if (peer->close_at_us != 0 && now >= peer->close_at_us)
			g_array_append_val(closing, peer->peer_id);
	}
	for (i = 0; i < closing->len; i++) {
		guint32 id;

		id = g_array_index(closing, guint32, i);
		/* emits peer-disconnected, which drops the peer */
		lrg_net_server_disconnect_peer(self->net, id);
		drop_peer(self, id);
	}
}

static void
autosave(LfServer *self)
{
	GHashTableIter iter;
	gpointer value;

	g_hash_table_iter_init(&iter, self->peers);
	while (g_hash_table_iter_next(&iter, NULL, &value))
		save_profile(self, (Peer *)value);
	save_realm(self);
	/* M16 (U16.5): the mods' changed state */
	if (self->mods != NULL) {
		g_autoptr(GError) error = NULL;

		if (!lf_server_mods_save(self->mods, &error))
			g_warning("online server: %s", error->message);
	}
}

void
lf_server_iterate(LfServer *self)
{
	gint64 now;
	gdouble elapsed;

	g_return_if_fail(LF_IS_SERVER(self));
	if (!self->running || self->iterating)
		return;
	self->iterating = TRUE;
	g_object_ref(self);

	lrg_net_server_poll(self->net);

	now = g_get_monotonic_time();
	elapsed = (gdouble)(now - self->last_iterate_us) / (gdouble)G_USEC_PER_SEC;
	self->last_iterate_us = now;
	if (elapsed > 0.0)
		lrg_mmo_realm_advance(self->realm, elapsed);
	lrg_mmo_realm_expire(self->realm, now);
	reap_peers(self, now);
	lf_server_social_iterate(self->social, now);
	datagrams_iterate(self, now);
	if (self->estate != NULL)
		lf_server_estate_sweep(self->estate);
	sweep_rooms(self);
	/* tab targeting: which player each foe fights, to its room */
	lf_server_relay_foe_targets(self, now);
	if (self->market != NULL)
		lf_server_market_sweep(self->market);
	if (self->crafting != NULL)
		lf_server_crafting_sweep(self->crafting);
	if (now - self->last_autosave_us >= AUTOSAVE_US) {
		self->last_autosave_us = now;
		autosave(self);
	}
	/* flush what the tick queued */
	lrg_net_server_poll(self->net);

	self->iterating = FALSE;
	g_object_unref(self);
}

static gboolean
poll_source(gpointer user_data)
{
	lf_server_iterate(LF_SERVER(user_data));
	return G_SOURCE_CONTINUE;
}

/* ------------------------------------------------------------------ */
/* Life cycle                                                         */

static void
lf_server_dispose(GObject *object)
{
	LfServer *self;

	self = LF_SERVER(object);
	lf_server_stop(self);
	if (self->rooms != NULL) {
		GHashTableIter iter;
		gpointer value;

		g_hash_table_iter_init(&iter, self->rooms);
		while (g_hash_table_iter_next(&iter, NULL, &value))
			room_close(self, (LfServerRoom *)value);
		g_hash_table_remove_all(self->rooms);
	}
	/* M16 (U16.5): the mods go while the store is still open */
	g_clear_object(&self->mods);
	/* M18: the services go before the world their authority borrows */
	g_clear_object(&self->estate);
	g_clear_object(&self->crafting);
	g_clear_object(&self->market);
	g_clear_object(&self->net);
	g_clear_object(&self->social);
	g_clear_object(&self->accounts);
	g_clear_object(&self->finder);
	g_clear_object(&self->pvp);
	g_clear_object(&self->raids);
	g_clear_object(&self->content);
	g_clear_object(&self->bots);
	g_clear_object(&self->groups);
	g_clear_object(&self->world);
	g_clear_pointer(&self->context, g_main_context_unref);
	G_OBJECT_CLASS(lf_server_parent_class)->dispose(object);
}

static void
lf_server_finalize(GObject *object)
{
	LfServer *self;

	self = LF_SERVER(object);
	g_clear_pointer(&self->by_account, g_hash_table_unref);
	g_clear_pointer(&self->peers, g_hash_table_unref);
	g_clear_pointer(&self->rooms, g_hash_table_unref);
	g_clear_pointer(&self->zones, g_hash_table_unref);
	g_clear_object(&self->replicator);
	g_clear_object(&self->realm);
	g_clear_object(&self->auth_gate);
	g_clear_object(&self->certificate);
	g_clear_object(&self->store);
	g_clear_object(&self->config);
	g_free(self->realm_name);
	g_free(self->motd);
	g_clear_pointer(&self->names, g_hash_table_unref);
	g_clear_pointer(&self->name_of, g_hash_table_unref);
	/* the gaps unit: the server's DTLS key does not outlive the server */
	if (self->datagram_key != NULL)
		g_unlink(self->datagram_key);
	if (self->datagram_cert != NULL)
		g_unlink(self->datagram_cert);
	if (self->datagram_dir != NULL)
		g_rmdir(self->datagram_dir);
	g_free(self->datagram_dir);
	g_free(self->datagram_cert);
	g_free(self->datagram_key);
	g_free(self->datagram_cert_pem);

	G_OBJECT_CLASS(lf_server_parent_class)->finalize(object);
}

static void
lf_server_class_init(LfServerClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_server_dispose;
	object_class->finalize = lf_server_finalize;

	/* LfServer::player-joined (account, display name): after the welcome */
	signals[SIGNAL_PLAYER_JOINED] = g_signal_new("player-joined", G_TYPE_FROM_CLASS(klass),
		G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 2, G_TYPE_STRING, G_TYPE_STRING);
	/* LfServer::player-left (account): after the profile was saved */
	signals[SIGNAL_PLAYER_LEFT] = g_signal_new("player-left", G_TYPE_FROM_CLASS(klass),
		G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 1, G_TYPE_STRING);
	/* LfServer::room-opened (LfServerRoom) */
	signals[SIGNAL_ROOM_OPENED] = g_signal_new("room-opened", G_TYPE_FROM_CLASS(klass),
		G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 1, LF_TYPE_SERVER_ROOM);
	/* LfServer::room-closed (key) */
	signals[SIGNAL_ROOM_CLOSED] = g_signal_new("room-closed", G_TYPE_FROM_CLASS(klass),
		G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 1, G_TYPE_STRING);
	/* LfServer::bot-message (account, opcode, payload): U17.3 */
	signals[SIGNAL_BOT_MESSAGE] = g_signal_new("bot-message", G_TYPE_FROM_CLASS(klass),
		G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 3, G_TYPE_STRING, G_TYPE_UINT,
		G_TYPE_VARIANT);
}

static void
lf_server_init(LfServer *self)
{
	self->peers = g_hash_table_new_full(g_direct_hash, g_direct_equal, NULL, peer_free);
	self->rooms = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_object_unref);
	self->zones = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	self->by_account = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
}

/*
 * party_members:
 * The presence's party resolver (LfServerPartyFunc): the accounts of
 * @account's party or raid group, and a name-plate colour slot from the
 * group's id (1 .. 255, the same for every member).  The server is
 * borrowed: it owns the presence, which drops the resolver first.
 */
static gchar **
party_members(
	LfServerSocial *social,
	const gchar    *account,
	guint          *slot,
	gpointer        user_data
){
	LfServer *self;
	gchar **members;
	guint64 id;

	(void)social;
	self = (LfServer *)user_data;
	if (self->groups == NULL)
		return NULL;
	members = lf_server_groups_list_members(self->groups, account);
	if (members == NULL)
		return NULL;
	id = lf_server_groups_get_group_id(self->groups, account);
	*slot = id != 0 ? (guint)((id - 1) % 255) + 1 : 1;
	return members;
}

LfServer *
lf_server_new(
	LfServerConfig  *config,
	GError         **error
){
	g_autoptr(LfServer) self = NULL;
	g_autoptr(GVariant) realm = NULL;
	g_autoptr(GVariant) stats = NULL;
	g_autofree gchar *location = NULL;
	const gchar *cert;
	const gchar *name;
	const gchar *motd;
	gdouble radius;

	g_return_val_if_fail(LF_IS_SERVER_CONFIG(config), NULL);

	if (!lf_server_config_validate(config, error))
		return NULL;

	self = (LfServer *)g_object_new(LF_TYPE_SERVER, NULL);
	self->config = (LfServerConfig *)g_object_ref(config);

	/* --- TLS --- */
	cert = lf_server_config_get_tls_certificate(config);
	if (cert[0] != '\0') {
		self->certificate = lf_online_tls_load_certificate(cert,
		                                                   lf_server_config_get_tls_key(config),
		                                                   error);
		if (self->certificate == NULL)
			return NULL;
	}

	/* --- the store: the realm record, converted when older --- */
	location = g_strdup(lf_server_config_get_store(config));
	if (location[0] == '\0') {
		g_free(location);
		location = lf_server_config_get_default_store();
	}
	self->store = lf_server_store_new(location, error);
	if (self->store == NULL)
		return NULL;
	realm = lf_server_store_load_realm(self->store, lf_server_config_get_realm_name(config), error);
	if (realm == NULL)
		return NULL;
	stats = lf_server_store_load_stats(self->store, NULL);
	if (!g_variant_lookup(realm, "created", "x", &self->realm_created))
		self->realm_created = 0;
	if (!g_variant_lookup(realm, "next-entity", "t", &self->next_entity) || self->next_entity == 0)
		self->next_entity = 1;
	if (stats != NULL) {
		guint32 peak;

		if (!g_variant_lookup(stats, "logins", "t", &self->logins))
			self->logins = 0;
		if (g_variant_lookup(stats, "peak-players", "u", &peak))
			self->peak_players = peak;
	}
	/* the gaps unit: the index of display names (empty before format 10's first log-ins) */
	self->names = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
	self->name_of = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
	{
		g_autoptr(GVariant) names = NULL;
		g_autoptr(GVariant) owners = NULL;
		GVariantIter iter;
		const gchar *folded;
		const gchar *account;

		names = lf_server_store_load_realm_section(self->store, "names", NULL);
		owners = names != NULL ? g_variant_lookup_value(names, "owners", G_VARIANT_TYPE("a{ss}")) : NULL;
		if (owners != NULL) {
			g_variant_iter_init(&iter, owners);
			while (g_variant_iter_next(&iter, "{&s&s}", &folded, &account)) {
				g_hash_table_replace(self->names, g_strdup(folded), g_strdup(account));
				g_hash_table_replace(self->name_of, g_strdup(account), g_strdup(folded));
			}
		}
	}
	/* the configured name and message win; the store remembers them */
	name = lf_server_config_get_realm_name(config);
	motd = lf_server_config_get_motd(config);
	self->realm_name = g_strdup(name);
	self->motd = g_strdup(motd);

	/* --- U16.3: the groups, as the store kept them --- */
	self->groups = lf_server_groups_new(self);
	if (!lf_server_groups_load(self->groups, error))
		return NULL;

	/* --- U17.1: the shared world: the clock, the receipt key --- */
	self->world = lf_server_world_new(self, error);
	if (self->world == NULL)
		return NULL;

	/* --- accounts: the worker opens its own connection to the store --- */
	self->accounts = lf_server_accounts_new(config, location, error);
	if (self->accounts == NULL)
		return NULL;

	/* --- U16.2: presence; its party slot is U16.3's groups (the M16
	 * integration): party chat reaches the group, name plates take the
	 * group's colour --- */
	self->social = lf_server_social_new(self);
	lf_server_social_set_party_func(self->social, party_members, self, NULL);

	/* --- realm, replication and the log-in gate --- */
	self->realm = lrg_mmo_realm_new(lf_server_config_get_max_players(config),
	                                (gint64)lf_server_config_get_idle_timeout(config) *
	                                G_USEC_PER_SEC);
	radius = lf_server_config_get_interest_radius(config);
	self->replicator = lrg_mmo_replicator_new(MAX_ENTITIES, lf_server_config_get_max_players(config),
	                                          radius / 2.0);
	self->auth_gate = lrg_mmo_gate_new(GATE_ORIGINS, lf_server_config_get_auth_burst(config),
	                                   lf_server_config_get_auth_rate(config));
	/* --- M18: trade and the auction houses, on the same store --- */
	self->market = lf_server_market_new(self, self->store, config, NULL, NULL, error);
	if (self->market == NULL)
		return NULL;
	/* --- M18 (U18.2): professions and crafting orders, on the market's ledger --- */
	self->crafting = lf_server_crafting_new(self, self->store, config, self->market, error);
	if (self->crafting == NULL)
		return NULL;
	/* --- M18 (U18.3): the estate, on the same store --- */
	self->estate = lf_server_estate_new(self, error);
	if (self->estate == NULL)
		return NULL;
	/* --- M18 integration: M17's realm characters are the market's (and
	 * crafting's) item authority, over the market's own rules --- */
	{
		g_autoptr(LfServerCharacterAuthority) authority = NULL;

		authority = lf_server_character_authority_new(self->world,
		                                              lf_server_market_get_authority(self->market));
		lf_server_market_set_authority(self->market, LF_SERVER_ITEM_AUTHORITY(authority));
	}

	g_signal_connect_object(self->realm, "tick", G_CALLBACK(on_tick), self, (GConnectFlags)0);
	g_signal_connect_object(self->realm, "session-ended", G_CALLBACK(on_session_ended), self,
	                        (GConnectFlags)0);

	/* --- M16 (U16.5): the server's mods (none without mods-dir) --- */
	self->mods = lf_server_mods_new(self);
	{
		g_autoptr(GError) local = NULL;

		/* a failing mod is logged and listed; it never stops the server */
		if (!lf_server_mods_load(self->mods, &local))
			g_message("online server: %s", local->message);
	}
	/* --- U17.3: the realm's bots (after the realm: they take its seats) --- */
	self->bots = lf_server_bots_new(self);
	/* --- M19 (U19.4): the big content (after the world and the bots it follows) --- */
	self->content = lf_server_content_new(self);
	/* the realm's own catalogue overlays (content-catalogue): a broken file stops the server */
	if (!lf_server_content_load_catalogue(self->content, error))
		return NULL;
	/* M19 integration: the server mods' big-content.yaml overlay it (the
	 * first mod loaded lowest); a mod's broken file is the mod's failure,
	 * logged, never the server's */
	{
		g_autoptr(GPtrArray) files = NULL;

		files = lf_server_mods_find_data_files(self->mods, LF_BIG_CONTENT_OVERLAY_FILE);
		if (files != NULL && files->len > 0) {
			g_autoptr(LfContentCatalogue) catalogue = NULL;
			g_autoptr(GError) local = NULL;

			g_ptr_array_add(files, NULL);
			catalogue = lf_content_catalogue_parse_overlay_files(
			                lf_server_content_get_catalogue(self->content),
			                (const gchar * const *)files->pdata, &local);
			if (catalogue != NULL)
				lf_server_content_set_catalogue(self->content, catalogue);
			else
				g_message("online server: the server mods' big content: %s", local->message);
		}
	}

	/* --- U19.1: the group finder, as the store kept it --- */
	self->finder = lf_server_finder_new(self, error);
	if (self->finder == NULL)
		return NULL;

	/* --- U19.2: player against player: the season, the match counter --- */
	self->pvp = lf_server_pvp_new(self, error);
	if (self->pvp == NULL)
		return NULL;

	/* --- M19 U19.3: the realm's raids (after the world: they stand foes in its rooms) --- */
	self->raids = lf_server_raids_new(self);
	if (!lf_server_raids_add_sites(self->raids, lf_server_config_get_raids_sites(config), error))
		return NULL;

	g_message("online server: realm \"%s\" (store %s, %u logins so far)", self->realm_name,
	          g_str_has_prefix(location, "postgres:") ? "postgres" : location,
	          (guint)self->logins);
	return g_steal_pointer(&self);
}

gboolean
lf_server_start(
	LfServer  *self,
	GError   **error
){
	g_autoptr(GError) local = NULL;
	const gchar *bind;
	guint max;

	g_return_val_if_fail(LF_IS_SERVER(self), FALSE);

	if (self->running)
		return TRUE;
	bind = lf_server_config_get_bind(self->config);
	self->net = lrg_net_server_new(bind[0] != '\0' ? bind : NULL,
	                               lf_server_config_get_port(self->config));
	/* room for refusals beyond the seats: a full realm still says so */
	max = lf_server_config_get_max_players(self->config);
	lrg_net_server_set_max_peers(self->net, max + MIN(max, 64u));
	if (self->certificate != NULL)
		lrg_net_server_set_tls_certificate(self->net, self->certificate);
	g_signal_connect_object(self->net, "peer-connected", G_CALLBACK(on_peer_connected), self,
	                        (GConnectFlags)0);
	g_signal_connect_object(self->net, "peer-disconnected", G_CALLBACK(on_peer_disconnected), self,
	                        (GConnectFlags)0);
	g_signal_connect_object(self->net, "message-received", G_CALLBACK(on_message), self,
	                        (GConnectFlags)0);
	if (!lrg_net_server_start(self->net, &local)) {
		g_set_error(error, LF_ERROR, LF_ERROR_IO, "cannot listen on %s:%u: %s",
		            bind[0] != '\0' ? bind : "*", lf_server_config_get_port(self->config),
		            local->message);
		g_clear_object(&self->net);
		return FALSE;
	}
	self->running = TRUE;
	self->last_iterate_us = g_get_monotonic_time();
	self->last_autosave_us = self->last_iterate_us;
	/* the thread-default context: a server may run on a thread of its own */
	{
		GSource *source;

		g_clear_pointer(&self->context, g_main_context_unref);
		self->context = g_main_context_ref_thread_default();
		source = g_timeout_source_new(5);
		g_source_set_callback(source, poll_source, self, NULL);
		self->source_id = g_source_attach(source, self->context);
		g_source_unref(source);
	}
	g_message("online server: listening on port %u (%s)", lrg_net_server_get_port(self->net),
	          self->certificate != NULL ? "TLS" : "plaintext, development only");
	return TRUE;
}

void
lf_server_stop(LfServer *self)
{
	GHashTableIter iter;
	gpointer value;
	g_autoptr(GArray) ids = NULL;
	g_autoptr(GError) groups_error = NULL;
	gint64 deadline;
	guint i;

	g_return_if_fail(LF_IS_SERVER(self));

	if (!self->running)
		return;

	/* U19.1: the finder is stored first, before its bots and players go */
	lf_server_finder_stop(self->finder);

	/* M19 (U19.4): the runs end first */
	lf_server_content_clear(self->content);
	/* U17.3: the bots leave first: their groups are not stored with them */
	lf_server_bots_clear(self->bots);
	/* M19: the raids' foes leave the rooms (what the raids store stays) */
	lf_server_raids_clear(self->raids);

	/* tell everyone, then give the bytes a moment to leave */
	g_hash_table_iter_init(&iter, self->peers);
	while (g_hash_table_iter_next(&iter, NULL, &value))
		server_refuse(self, (Peer *)value, LF_ONLINE_REFUSAL_SHUTDOWN, "the server is stopping");
	deadline = g_get_monotonic_time() + CLOSE_GRACE_US;
	do {
		lrg_net_server_poll(self->net);
		g_main_context_iteration(self->context, FALSE);
	} while (g_get_monotonic_time() < deadline && g_hash_table_size(self->peers) > 0);

	ids = g_array_new(FALSE, FALSE, sizeof(guint32));
	g_hash_table_iter_init(&iter, self->peers);
	while (g_hash_table_iter_next(&iter, NULL, &value))
		g_array_append_val(ids, ((Peer *)value)->peer_id);
	for (i = 0; i < ids->len; i++)
		drop_peer(self, g_array_index(ids, guint32, i));

	if (!lf_server_groups_save(self->groups, &groups_error))
		g_warning("online server: %s", groups_error->message);
	g_clear_error(&groups_error);
	if (!lf_server_world_save(self->world, &groups_error))
		g_warning("online server: %s", groups_error->message);
	lf_server_world_save_rooms(self->world);
	g_clear_error(&groups_error);
	if (self->pvp != NULL && !lf_server_pvp_save(self->pvp, &groups_error))
		g_warning("online server: %s", groups_error->message);
	save_realm(self);
	if (self->mods != NULL) {
		g_autoptr(GError) error = NULL;

		if (!lf_server_mods_save(self->mods, &error))
			g_warning("online server: %s", error->message);
	}
	if (self->source_id != 0) {
		GSource *source;

		source = g_main_context_find_source_by_id(self->context, self->source_id);
		if (source != NULL)
			g_source_destroy(source);
		self->source_id = 0;
	}
	self->running = FALSE;
	lrg_net_server_stop(self->net);
	g_message("online server: stopped");
}

gboolean
lf_server_is_running(LfServer *self)
{
	g_return_val_if_fail(LF_IS_SERVER(self), FALSE);
	return self->running;
}

guint
lf_server_get_port(LfServer *self)
{
	g_return_val_if_fail(LF_IS_SERVER(self), 0);
	return self->net != NULL ? lrg_net_server_get_port(self->net)
	                         : lf_server_config_get_port(self->config);
}

LfServerConfig *
lf_server_get_config(LfServer *self)
{
	g_return_val_if_fail(LF_IS_SERVER(self), NULL);
	return self->config;
}

LfServerStore *
lf_server_get_store(LfServer *self)
{
	g_return_val_if_fail(LF_IS_SERVER(self), NULL);
	return self->store;
}

LfServerAccounts *
lf_server_get_accounts(LfServer *self)
{
	g_return_val_if_fail(LF_IS_SERVER(self), NULL);
	return self->accounts;
}

const gchar *
lf_server_get_realm_name(LfServer *self)
{
	g_return_val_if_fail(LF_IS_SERVER(self), NULL);
	return self->realm_name;
}

guint
lf_server_get_player_count(LfServer *self)
{
	g_return_val_if_fail(LF_IS_SERVER(self), 0);
	/* players, not the realm's bots (lf_server_get_bot_count()) */
	return lrg_mmo_realm_get_session_count(self->realm) - lrg_mmo_realm_get_local_count(self->realm);
}

guint
lf_server_get_room_count(LfServer *self)
{
	g_return_val_if_fail(LF_IS_SERVER(self), 0);
	return g_hash_table_size(self->rooms);
}

LfServerRoom *
lf_server_get_room(
	LfServer    *self,
	const gchar *key
){
	g_return_val_if_fail(LF_IS_SERVER(self), NULL);
	g_return_val_if_fail(key != NULL, NULL);
	return (LfServerRoom *)g_hash_table_lookup(self->rooms, key);
}

LfServerRoom *
lf_server_open_room(
	LfServer     *self,
	const gchar  *key,
	GError      **error
){
	g_return_val_if_fail(LF_IS_SERVER(self), NULL);
	g_return_val_if_fail(key != NULL, NULL);
	return open_room(self, key, error);
}

const gchar *
lf_server_get_player_room(
	LfServer    *self,
	const gchar *account
){
	Peer *peer;

	g_return_val_if_fail(LF_IS_SERVER(self), NULL);
	peer = find_account(self, account);
	return peer != NULL ? peer->room : NULL;
}

gboolean
lf_server_get_player_position(
	LfServer    *self,
	const gchar *account,
	gdouble     *position
){
	Peer *peer;

	g_return_val_if_fail(LF_IS_SERVER(self), FALSE);
	g_return_val_if_fail(position != NULL, FALSE);

	peer = find_account(self, account);
	if (peer == NULL || peer->room == NULL)
		return FALSE;
	memcpy(position, peer->pos, sizeof(peer->pos));
	return TRUE;
}

gboolean
lf_server_kick(
	LfServer    *self,
	const gchar *account,
	const gchar *reason
){
	Peer *peer;

	g_return_val_if_fail(LF_IS_SERVER(self), FALSE);

	peer = find_account(self, account);
	if (peer == NULL)
		return FALSE;
	server_refuse(self, peer, LF_ONLINE_REFUSAL_KICKED,
	              reason != NULL && reason[0] != '\0' ? reason : "removed by an administrator");
	return TRUE;
}

guint64
lf_server_get_dropped_messages(LfServer *self)
{
	g_return_val_if_fail(LF_IS_SERVER(self), 0);
	return self->dropped;
}

guint64
lf_server_get_clamped_inputs(LfServer *self)
{
	g_return_val_if_fail(LF_IS_SERVER(self), 0);
	return self->clamped;
}

/* ------------------------------------------------------------------ */
/* U16.2: presence                                                    */

LfServerSocial *
lf_server_get_social(LfServer *self)
{
	g_return_val_if_fail(LF_IS_SERVER(self), NULL);
	return self->social;
}

/* ------------------------------------------------------------------ */
/* M18 (U18.1): what the services on the server need of it            */

LfServerMarket *
lf_server_get_market(LfServer *server)
{
	g_return_val_if_fail(LF_IS_SERVER(server), NULL);
	return server->market;
}

LfServerCrafting *
lf_server_get_crafting(LfServer *server)
{
	g_return_val_if_fail(LF_IS_SERVER(server), NULL);
	return server->crafting;
}

LfServerEstate *
lf_server_get_estate(LfServer *server)
{
	g_return_val_if_fail(LF_IS_SERVER(server), NULL);
	return server->estate;
}

gboolean
lf_server_send_to(
	LfServer       *self,
	const gchar    *account,
	LfOnlineOpcode  opcode,
	GVariant       *payload
){
	g_autoptr(GVariant) owned = NULL;
	Peer *peer;

	g_return_val_if_fail(LF_IS_SERVER(self), FALSE);
	g_return_val_if_fail(payload != NULL, FALSE);

	owned = g_variant_ref_sink(payload);
	peer = account != NULL ? find_account(self, account) : NULL;
	if (peer == NULL || lf_online_opcode_is_from_client((guint)opcode))
		return FALSE;
	/* send_message() takes the payload as floating: a full reference
	 * is borrowed by lf_online_encode()'s sink and unref, so owned stays
	 * ours to drop */
	return send_message(self, peer, opcode, owned);
}

guint
lf_server_notify(
	LfServer           *self,
	const gchar        *account,
	LfOnlineNoticeKind  kind,
	const gchar        *text
){
	g_autofree gchar *line = NULL;
	GHashTableIter iter;
	gpointer value;
	guint reached;

	g_return_val_if_fail(LF_IS_SERVER(self), 0);
	g_return_val_if_fail(text != NULL, 0);

	/* a notice is valid UTF-8 within the wire's limit */
	line = g_utf8_make_valid(text, -1);
	if (strlen(line) > LF_ONLINE_MAX_TEXT) {
		gchar *end;

		end = g_utf8_find_prev_char(line, line + LF_ONLINE_MAX_TEXT);
		if (end != NULL)
			*end = '\0';
	}
	if (kind > LF_ONLINE_NOTICE_SHUTDOWN)
		kind = LF_ONLINE_NOTICE_INFO;
	reached = 0;
	g_hash_table_iter_init(&iter, self->peers);
	while (g_hash_table_iter_next(&iter, NULL, &value)) {
		Peer *peer;

		peer = (Peer *)value;
		if (peer->identity == NULL || peer->close_at_us != 0)
			continue;
		if (account != NULL &&
		    g_strcmp0(lf_server_identity_get_account(peer->identity), account) != 0)
			continue;
		send_notice(self, peer, kind, line);
		reached++;
	}
	return reached;
}

guint
lf_server_announce(
	LfServer           *self,
	LfOnlineNoticeKind  kind,
	const gchar        *text
){
	g_return_val_if_fail(LF_IS_SERVER(self), 0);
	g_return_val_if_fail(text != NULL, 0);
	return lf_server_notify(self, NULL, kind, text);
}

gchar **
lf_server_list_players(LfServer *self)
{
	GHashTableIter iter;
	gpointer value;
	GPtrArray *accounts;

	g_return_val_if_fail(LF_IS_SERVER(self), NULL);

	accounts = g_ptr_array_new();
	g_hash_table_iter_init(&iter, self->peers);
	while (g_hash_table_iter_next(&iter, NULL, &value)) {
		Peer *peer;

		peer = (Peer *)value;
		if (peer->identity != NULL && peer->close_at_us == 0)
			g_ptr_array_add(accounts, g_strdup(lf_server_identity_get_account(peer->identity)));
	}
	g_ptr_array_sort_values(accounts, (GCompareFunc)g_strcmp0);
	g_ptr_array_add(accounts, NULL);
	return (gchar **)g_ptr_array_free(accounts, FALSE);
}

const gchar *
lf_server_get_player_display_name(
	LfServer    *self,
	const gchar *account
){
	Peer *peer;

	g_return_val_if_fail(LF_IS_SERVER(self), NULL);
	peer = account != NULL ? find_account(self, account) : NULL;
	return peer != NULL ? lf_server_identity_get_display_name(peer->identity) : NULL;
}

guint64
lf_server_get_player_entity(
	LfServer    *self,
	const gchar *account
){
	Peer *peer;

	g_return_val_if_fail(LF_IS_SERVER(self), 0);
	peer = account != NULL ? find_account(self, account) : NULL;
	return peer != NULL && peer->room != NULL ? peer->entity_id : 0;
}

gboolean
lf_server_is_player_guest(
	LfServer    *self,
	const gchar *account
){
	Peer *peer;

	g_return_val_if_fail(LF_IS_SERVER(self), FALSE);
	peer = account != NULL ? find_account(self, account) : NULL;
	return peer != NULL && lf_server_identity_is_guest(peer->identity);
}

LfOnlineRole
lf_server_get_player_role(
	LfServer    *self,
	const gchar *account
){
	Peer *peer;
	gint value;

	g_return_val_if_fail(LF_IS_SERVER(self), LF_ONLINE_ROLE_PLAYER);
	peer = account != NULL ? find_account(self, account) : NULL;
	if (peer == NULL || peer->role == NULL || lf_server_identity_is_guest(peer->identity))
		return LF_ONLINE_ROLE_PLAYER;
	/* an unknown stored role is a player, never staff */
	if (!lf_enum_from_nick(LF_TYPE_ONLINE_ROLE, peer->role, &value))
		return LF_ONLINE_ROLE_PLAYER;
	return (LfOnlineRole)value;
}

gboolean
lf_server_set_player_role(
	LfServer     *self,
	const gchar  *account,
	LfOnlineRole  role
){
	Peer *peer;

	g_return_val_if_fail(LF_IS_SERVER(self), FALSE);
	peer = account != NULL ? find_account(self, account) : NULL;
	if (peer == NULL || lf_server_identity_is_guest(peer->identity) ||
	    (guint)role > LF_ONLINE_ROLE_ADMIN)
		return FALSE;
	g_free(peer->role);
	peer->role = g_strdup(lf_enum_to_nick(LF_TYPE_ONLINE_ROLE, (gint)role));
	save_profile(self, peer);
	return TRUE;
}

gboolean
lf_server_set_player_flags(
	LfServer    *self,
	const gchar *account,
	guint32      flags
){
	Peer *peer;

	g_return_val_if_fail(LF_IS_SERVER(self), FALSE);
	peer = account != NULL ? find_account(self, account) : NULL;
	if (peer == NULL)
		return FALSE;
	if (peer->flags != flags) {
		peer->flags = flags;
		publish_body(self, peer);
	}
	return TRUE;
}

/* ------------------------------------------------------------------ */
/* U16.3: what the groups need                                        */

LfServerGroups *
lf_server_get_groups(LfServer *self)
{
	g_return_val_if_fail(LF_IS_SERVER(self), NULL);
	return self->groups;
}

const gchar *
lf_server_find_player(
	LfServer    *self,
	const gchar *name
){
	GHashTableIter iter;
	gpointer value;
	Peer *peer;
	g_autofree gchar *folded = NULL;

	g_return_val_if_fail(LF_IS_SERVER(self), NULL);

	if (name == NULL || name[0] == '\0' || !g_utf8_validate(name, -1, NULL))
		return NULL;
	peer = find_account(self, name);
	if (peer != NULL)
		return lf_server_identity_get_account(peer->identity);
	folded = g_utf8_casefold(name, -1);
	g_hash_table_iter_init(&iter, self->peers);
	while (g_hash_table_iter_next(&iter, NULL, &value)) {
		g_autofree gchar *display = NULL;

		peer = (Peer *)value;
		if (peer->identity == NULL || peer->close_at_us != 0)
			continue;
		display = g_utf8_casefold(lf_server_identity_get_display_name(peer->identity), -1);
		if (g_strcmp0(display, folded) == 0)
			return lf_server_identity_get_account(peer->identity);
	}
	return NULL;
}

/* ------------------------------------------------------------------ */
/* M16 (U16.5): what server mods reach                                */

LfServerMods *
lf_server_get_mods(LfServer *self)
{
	g_return_val_if_fail(LF_IS_SERVER(self), NULL);
	return self->mods;
}

guint64
lf_server_get_tick(LfServer *self)
{
	g_return_val_if_fail(LF_IS_SERVER(self), 0);
	return self->tick;
}

/* ------------------------------------------------------------------ */
/* U17.1: what the shared world needs                                 */

LfServerWorld *
lf_server_get_world(LfServer *self)
{
	g_return_val_if_fail(LF_IS_SERVER(self), NULL);
	return self->world;
}

gboolean
lf_server_teleport_player(
	LfServer    *self,
	const gchar *account,
	gdouble      x,
	gdouble      y,
	gdouble      z
){
	Peer *peer;

	g_return_val_if_fail(LF_IS_SERVER(self), FALSE);

	peer = account != NULL ? find_account(self, account) : NULL;
	if (peer == NULL || peer->room == NULL || !isfinite(x) || !isfinite(y) || !isfinite(z))
		return FALSE;
	peer->pos[0] = x;
	peer->pos[1] = y;
	peer->pos[2] = z;
	publish_body(self, peer);
	/* the next state message carries it even when nothing else moved */
	peer->last_state_us = 0;
	return TRUE;
}

GPtrArray *
lf_server_list_room_players(
	LfServer    *self,
	const gchar *key
){
	GHashTableIter iter;
	gpointer value;
	GPtrArray *out;

	g_return_val_if_fail(LF_IS_SERVER(self), NULL);

	out = g_ptr_array_new_with_free_func(g_free);
	if (key == NULL)
		return out;
	g_hash_table_iter_init(&iter, self->peers);
	while (g_hash_table_iter_next(&iter, NULL, &value)) {
		Peer *peer;

		peer = (Peer *)value;
		if (peer->identity != NULL && peer->close_at_us == 0 && g_strcmp0(peer->room, key) == 0)
			g_ptr_array_add(out, g_strdup(lf_server_identity_get_account(peer->identity)));
	}
	g_ptr_array_sort_values(out, (GCompareFunc)g_strcmp0);
	return out;
}

/* ------------------------------------------------------------------ */
/* U17.3: bots, players without a connection                          */

gboolean
lf_server_account_is_bot(const gchar *account)
{
	return account != NULL && g_str_has_prefix(account, LF_SERVER_BOT_PREFIX);
}

LfServerFinder *
lf_server_get_finder(LfServer *self)
{
	g_return_val_if_fail(LF_IS_SERVER(self), NULL);
	return self->finder;
}

LfServerContent *
lf_server_get_content(LfServer *self)
{
	g_return_val_if_fail(LF_IS_SERVER(self), NULL);
	return self->content;
}

LfServerBots *
lf_server_get_bots(LfServer *self)
{
	g_return_val_if_fail(LF_IS_SERVER(self), NULL);
	return self->bots;
}

/* --- U19.2 --- */

LfServerPvp *
lf_server_get_pvp(LfServer *self)
{
	g_return_val_if_fail(LF_IS_SERVER(self), NULL);
	return self->pvp;
}

LfServerRaids *
lf_server_get_raids(LfServer *self)
{
	g_return_val_if_fail(LF_IS_SERVER(self), NULL);
	return self->raids;
}

/* puts @peer into the room @key at a point (the realm zone, the body) */
static gboolean
place_peer(
	LfServer     *self,
	Peer         *peer,
	const gchar  *key,
	gdouble       x,
	gdouble       y,
	gdouble       z,
	gdouble       yaw,
	GError      **error
){
	g_autoptr(GError) local = NULL;
	LfServerRoom *room;

	if (g_strcmp0(peer->room, key) != 0) {
		room = open_room(self, key, error);
		if (room == NULL)
			return FALSE;
		if (!lrg_mmo_realm_enter_zone(self->realm, peer->peer_id, key, &local)) {
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "%s: %s", key,
			            g_error_matches(local, G_IO_ERROR, G_IO_ERROR_NO_SPACE)
			            ? "the place is full" : local->message);
			return FALSE;
		}
		leave_room(self, peer);
		g_free(peer->room);
		peer->room = g_strdup(key);
		room->players++;
	}
	peer->pos[0] = x;
	peer->pos[1] = y;
	peer->pos[2] = z;
	peer->yaw = fmod(yaw, 360.0);
	publish_body(self, peer);
	return TRUE;
}

gboolean
lf_server_add_bot(
	LfServer     *self,
	const gchar  *account,
	const gchar  *display_name,
	const gchar  *key,
	gdouble       x,
	gdouble       y,
	gdouble       z,
	gdouble       yaw,
	GError      **error
){
	g_autoptr(GError) local = NULL;
	Peer *peer;
	guint32 peer_id;

	g_return_val_if_fail(LF_IS_SERVER(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (!lf_server_account_is_bot(account) || !lf_online_account_is_valid(account) ||
	    !lf_online_display_name_is_valid(display_name)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "not a bot's name: %s",
		            account != NULL ? account : "(null)");
		return FALSE;
	}
	if (key == NULL || !lf_online_room_key_parse(key, NULL, NULL, NULL) || !isfinite(x) ||
	    !isfinite(y) || !isfinite(z) || !isfinite(yaw)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "not a place for a bot");
		return FALSE;
	}
	if (find_account(self, account) != NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "%s is playing already", account);
		return FALSE;
	}

	/* a seat of the realm like a player's, without a connection */
	peer_id = lrg_mmo_realm_login_local(self->realm, account, &local);
	if (peer_id == 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "%s",
		            g_error_matches(local, G_IO_ERROR, G_IO_ERROR_NO_SPACE)
		            ? "the realm is full" : local->message);
		return FALSE;
	}
	peer = g_new0(Peer, 1);
	peer->peer_id = peer_id;
	peer->origin = g_strdup("bot");
	peer->connected_us = g_get_monotonic_time();
	peer->generation = ++self->generation;
	peer->bot = TRUE;
	peer->created = g_get_real_time() / G_USEC_PER_SEC;
	peer->role = g_strdup("bot");
	/* guest-like: nothing of a bot is stored */
	peer->identity = lf_server_identity_new(account, display_name, "", 0, TRUE);
	peer->entity_id = self->next_entity++;
	g_hash_table_replace(self->peers, GUINT_TO_POINTER(peer_id), peer);
	index_peer(self, peer);
	g_signal_emit(self, signals[SIGNAL_PLAYER_JOINED], 0, account, display_name);
	/* the realm character exists now: the bot enters its room */
	if (!place_peer(self, peer, key, x, y, z, yaw, error)) {
		lf_server_remove_bot(self, account);
		return FALSE;
	}
	return TRUE;
}

gboolean
lf_server_remove_bot(
	LfServer    *self,
	const gchar *account
){
	Peer *peer;

	g_return_val_if_fail(LF_IS_SERVER(self), FALSE);

	peer = find_account(self, account);
	if (peer == NULL || !peer->bot)
		return FALSE;
	drop_peer(self, peer->peer_id);
	return TRUE;
}

gboolean
lf_server_place_bot(
	LfServer     *self,
	const gchar  *account,
	const gchar  *key,
	gdouble       x,
	gdouble       y,
	gdouble       z,
	gdouble       yaw,
	GError      **error
){
	Peer *peer;

	g_return_val_if_fail(LF_IS_SERVER(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	peer = find_account(self, account);
	if (peer == NULL || !peer->bot) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no bot %s", account != NULL ? account : "");
		return FALSE;
	}
	if (!isfinite(x) || !isfinite(y) || !isfinite(z) || !isfinite(yaw) ||
	    (key != NULL && !lf_online_room_key_parse(key, NULL, NULL, NULL))) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "not a place for a bot");
		return FALSE;
	}
	return place_peer(self, peer, key != NULL ? key : peer->room, x, y, z, yaw, error);
}

gboolean
lf_server_is_player_bot(
	LfServer    *self,
	const gchar *account
){
	Peer *peer;

	g_return_val_if_fail(LF_IS_SERVER(self), FALSE);

	peer = find_account(self, account);
	return peer != NULL && peer->bot;
}

guint
lf_server_get_bot_count(LfServer *self)
{
	g_return_val_if_fail(LF_IS_SERVER(self), 0);
	return lrg_mmo_realm_get_local_count(self->realm);
}

gboolean
lf_server_get_player_yaw(
	LfServer    *self,
	const gchar *account,
	gdouble     *out_yaw
){
	Peer *peer;

	g_return_val_if_fail(LF_IS_SERVER(self), FALSE);
	g_return_val_if_fail(out_yaw != NULL, FALSE);

	peer = find_account(self, account);
	if (peer == NULL || peer->room == NULL) {
		*out_yaw = 0.0;
		return FALSE;
	}
	*out_yaw = peer->yaw;
	return TRUE;
}

guint64
lf_server_get_player_entity_id(
	LfServer    *self,
	const gchar *account
){
	Peer *peer;

	g_return_val_if_fail(LF_IS_SERVER(self), 0);

	peer = account != NULL ? find_account(self, account) : NULL;
	return peer != NULL && peer->identity != NULL ? peer->entity_id : 0;
}

const gchar *
lf_server_find_player_by_entity(
	LfServer *self,
	guint64   entity
){
	GHashTableIter iter;
	gpointer value;

	g_return_val_if_fail(LF_IS_SERVER(self), NULL);

	if (entity == 0)
		return NULL;
	g_hash_table_iter_init(&iter, self->peers);
	while (g_hash_table_iter_next(&iter, NULL, &value)) {
		Peer *peer;

		peer = (Peer *)value;
		if (peer->identity != NULL && peer->close_at_us == 0 && peer->entity_id == entity)
			return lf_server_identity_get_account(peer->identity);
	}
	return NULL;
}
