/*
 * lf-online-client.c - the client side of librefall's online play
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M16 unit U16.1.  Every inbound message passes lf_online_decode() (the
 * server is not trusted to send well-formed data either); replication
 * pages are applied atomically by LrgMmoReplica and acknowledged; the
 * player's own movement is predicted with LrgMmoPrediction, one input
 * per server tick.
 */

#include "librefall.h"
#include "online/lf-online-datagram-private.h"
#include "online/lf-world-game-private.h"
#include "online/lf-online-presence-private.h"

#include <math.h>
#include <string.h>
#include <libregnum.h>

G_DEFINE_ENUM_TYPE(LfOnlineState, lf_online_state,
	G_DEFINE_ENUM_VALUE(LF_ONLINE_STATE_OFFLINE, "offline"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_STATE_CONNECTING, "connecting"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_STATE_AUTHENTICATING, "authenticating"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_STATE_ONLINE, "online"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_STATE_REFUSED, "refused"),
	G_DEFINE_ENUM_VALUE(LF_ONLINE_STATE_FAILED, "failed"))

/* inputs go out at the server's tick rate, pings to keep the seat */
#define INPUT_INTERVAL_US (50 * G_TIME_SPAN_MILLISECOND)
#define PING_INTERVAL_US (5 * G_TIME_SPAN_SECOND)
#define REPLICA_CAPACITY (4096)
#define PREDICTION_CAPACITY (512)
#define CONNECT_TIMEOUT_MS (10000)

/* smaller movements are not worth an input */
#define MOVE_EPSILON (0.001)

struct _LfOnlineClient {
	GObject           parent_instance;
	LrgNetClient     *net;
	LrgNetClient     *stale_net;     /* closed while its poll ran: released after it */
	guint             polling;
	GTlsDatabase     *trust;
	gboolean          plaintext;
	gchar            *version;
	guint             protocol;
	LfOnlineState     state;
	guint             attempt;       /* matches a finished connect to its request */

	/* the hello, kept until sent (the secret is wiped then) */
	LfOnlineMode      mode;
	gchar            *account_request;
	gchar            *secret;
	gchar            *display_request;
	gchar            *profile;

	/* the welcome */
	gchar            *realm_name;
	gchar            *motd;
	gchar            *account;
	gchar            *display_name;
	gchar            *token;
	gint64            token_expires;
	gboolean          guest;
	guint64           entity_id;
	gchar            *server_version;

	/* refusal or failure */
	LfOnlineRefusal   refusal;
	gchar            *refusal_message;

	/* replication and prediction */
	LrgMmoReplica    *replica;
	GHashTable       *known;         /* guint64* entity ids the replica holds */
	gchar            *stream;
	LrgMmoPrediction *prediction;
	gchar            *room;
	gboolean          have_server_position;
	gdouble           server_pos[3];
	guint64           server_ack;
	gdouble           wanted[3];
	gdouble           wanted_yaw;
	gdouble           sent_yaw;
	gboolean          have_wanted;
	gint64            last_state_us;

	/* sequences and timers */
	guint64           out_sequence;
	guint64           in_sequence;
	guint64           input_sequence;
	gint64            last_input_us;
	gint64            last_ping_us;
	gint              latency_ms;

	/* U16.2: the chat log, the roster, friends */
	LfOnlinePresence *presence;
	/* M16 (U16.5): the server's mods */
	GVariant         *manifest;      /* the last mods message, or NULL */
	GHashTable       *local_mods;    /* id -> version: the game's client mods; NULL: unchecked */
	guint64           next_request;
	guint64           rule_waiting;  /* the rule request being waited for */
	GVariant         *rule_answer;   /* its "(bv)" answer */
	LfHookBus        *rule_bus;      /* owned while rules are bound */
	GArray           *rule_handlers; /* guint handler ids on rule_bus */
	guint             rule_timeout_ms;
	guint64           rule_timeouts;

	/* the gaps unit: the room state's datagram channel */
	gboolean          want_datagrams;
	gchar            *host;          /* the realm's host, for the UDP end */
	LfDatagramEnd    *datagram;
	gboolean          datagram_reported;
	guint64           datagram_states;
	guint64           datagram_in_sequence;
	gint64            datagram_keepalive_us;
	gint              datagram_handshake_ms;
	gint64            datagram_up_us;

	/* the gaps unit: the realm's rule answers kept, and those asked in the background */
	GHashTable       *rule_cache;    /* "hook|fields" -> RuleCached* */
	GHashTable       *rule_async;    /* guint64* request id -> "hook|fields" */
	GHashTable       *rule_asking;   /* "hook|fields" being asked (no second request) */
};

/* the gaps unit: how long a rule's answer stands for the same fields */
#define RULE_CACHE_US (10 * G_TIME_SPAN_SECOND)

/* the gaps unit: answers kept at most (the cache is emptied when full) */
#define RULE_CACHE_MAX (512)

typedef struct {
	GVariant *value;
	gint64    at_us;
} RuleCached;

static void
rule_cached_free(gpointer data)
{
	RuleCached *cached;

	cached = (RuleCached *)data;
	g_variant_unref(cached->value);
	g_free(cached);
}

G_DEFINE_FINAL_TYPE(LfOnlineClient, lf_online_client, G_TYPE_OBJECT)

enum {
	SIGNAL_STATE_CHANGED,
	SIGNAL_NOTICE,
	SIGNAL_MESSAGE,
	SIGNAL_COMMAND_RESULT,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

static void
wipe(gchar **secret)
{
	if (*secret != NULL)
		memset(*secret, 0, strlen(*secret));
	g_clear_pointer(secret, g_free);
}

static void
set_state(
	LfOnlineClient *self,
	LfOnlineState   state
){
	if (self->state == state)
		return;
	self->state = state;
	g_signal_emit(self, signals[SIGNAL_STATE_CHANGED], 0, (gint)state);
}

static void
release_net(LrgNetClient *net)
{
	lrg_net_client_disconnect(net);
	g_object_unref(net);
}

/*
 * close_connection:
 * A handler of the connection's own signals (a refusal, a broken
 * frame) closes it while lrg_net_client_poll() runs on it: the client
 * is then only detached here and released when the poll returns
 * (poll_net()).
 */
static void
close_connection(LfOnlineClient *self)
{
	if (self->net != NULL) {
		g_signal_handlers_disconnect_by_data(self->net, self);
		if (self->polling > 0) {
			if (self->stale_net != NULL)
				release_net(self->stale_net);
			self->stale_net = g_steal_pointer(&self->net);
		} else {
			release_net(g_steal_pointer(&self->net));
		}
	}
	g_clear_object(&self->replica);
	g_hash_table_remove_all(self->known);
	g_clear_object(&self->prediction);
	g_clear_pointer(&self->room, g_free);
	self->have_server_position = FALSE;
	self->have_wanted = FALSE;
	wipe(&self->secret);
	/* M16 (U16.5): the server's rules end with the connection */
	lf_online_client_unbind_rules(self);
	self->rule_waiting = 0;
	g_clear_pointer(&self->rule_answer, g_variant_unref);
	/* the gaps unit: the rules' answers belong to the connection (the
	 * tables live as long as the client; a close empties them) */
	g_hash_table_remove_all(self->rule_cache);
	g_hash_table_remove_all(self->rule_async);
	g_hash_table_remove_all(self->rule_asking);
	/* the gaps unit: so does the datagram channel */
	g_clear_pointer(&self->datagram, lf_datagram_end_free);
	self->datagram_reported = FALSE;
	self->datagram_states = 0;
	self->datagram_in_sequence = 0;
	self->datagram_handshake_ms = -1;
}

static void
fail(
	LfOnlineClient  *self,
	LfOnlineState    state,
	LfOnlineRefusal  refusal,
	const gchar     *message
){
	g_free(self->refusal_message);
	self->refusal_message = g_strdup(message);
	self->refusal = refusal;
	close_connection(self);
	set_state(self, state);
}

/* polls the connection, then releases one its handlers closed */
static void
poll_net(LfOnlineClient *self)
{
	LrgNetClient *net;

	if (self->net == NULL)
		return;
	net = (LrgNetClient *)g_object_ref(self->net);
	self->polling++;
	lrg_net_client_poll(net);
	self->polling--;
	g_object_unref(net);
	if (self->polling == 0 && self->stale_net != NULL)
		release_net(g_steal_pointer(&self->stale_net));
}

static gboolean
send_frame(
	LfOnlineClient *self,
	GBytes         *frame
){
	g_autoptr(LrgNetMessage) message = NULL;
	g_autoptr(GError) error = NULL;

	if (self->net == NULL)
		return FALSE;
	message = lrg_net_message_new(LRG_NET_MESSAGE_TYPE_DATA, 0, 0, frame);
	if (!lrg_net_client_send(self->net, message, &error)) {
		g_debug("online client: %s", error->message);
		return FALSE;
	}
	return TRUE;
}

gboolean
lf_online_client_send(
	LfOnlineClient *self,
	LfOnlineOpcode  opcode,
	GVariant       *payload
){
	g_autoptr(GBytes) frame = NULL;
	g_autoptr(GError) error = NULL;

	g_return_val_if_fail(LF_IS_ONLINE_CLIENT(self), FALSE);
	g_return_val_if_fail(payload != NULL, FALSE);

	frame = lf_online_encode(opcode, ++self->out_sequence, payload, &error);
	if (frame == NULL) {
		g_warning("online client: %s", error->message);
		return FALSE;
	}
	return send_frame(self, frame);
}

gboolean
lf_online_client_send_raw(
	LfOnlineClient *self,
	GBytes         *frame
){
	g_return_val_if_fail(LF_IS_ONLINE_CLIENT(self), FALSE);
	g_return_val_if_fail(frame != NULL, FALSE);
	return send_frame(self, frame);
}

/* ------------------------------------------------------------------ */
/* Inbound                                                            */

static void
handle_welcome(
	LfOnlineClient *self,
	GVariant       *payload
){
	guint32 protocol;
	const gchar *version;
	const gchar *realm;
	const gchar *motd;
	const gchar *account;
	const gchar *display;
	const gchar *token;
	gint64 expires;
	gboolean guest;
	guint64 entity;
	guint32 hz;

	g_variant_get(payload, "(u&s&s&s&s&s&sxbtu)", &protocol, &version, &realm, &motd, &account,
	              &display, &token, &expires, &guest, &entity, &hz);
	(void)protocol;
	(void)hz;
	g_free(self->server_version);
	self->server_version = g_strdup(version);
	g_free(self->realm_name);
	self->realm_name = g_strdup(realm);
	g_free(self->motd);
	self->motd = g_strdup(motd);
	g_free(self->account);
	self->account = g_strdup(account);
	g_free(self->display_name);
	self->display_name = g_strdup(display);
	wipe(&self->token);
	self->token = g_strdup(token);
	self->token_expires = expires;
	self->guest = guest;
	self->entity_id = entity;
	set_state(self, LF_ONLINE_STATE_ONLINE);
	lf_online_presence_welcomed(self->presence);
	/* the gaps unit: the room state over DTLS when the realm offers it */
	if (self->want_datagrams && self->state == LF_ONLINE_STATE_ONLINE)
		lf_online_client_send(self, LF_ONLINE_OPCODE_DATAGRAM_REQUEST, g_variant_new("(b)", TRUE));
}

static void handle_state(LfOnlineClient *self, GVariant *payload);

/* the gaps unit: keeps a rule's answer for @key */
static void
rule_cache_store(
	LfOnlineClient *self,
	const gchar    *key,
	GVariant       *value
){
	RuleCached *cached;

	if (g_hash_table_size(self->rule_cache) >= RULE_CACHE_MAX)
		g_hash_table_remove_all(self->rule_cache);
	cached = g_new0(RuleCached, 1);
	cached->value = g_variant_ref(value);
	cached->at_us = g_get_monotonic_time();
	g_hash_table_replace(self->rule_cache, g_strdup(key), cached);
}

/* the gaps unit: tells the realm the channel is up or gone (the state
 * then comes over TLS again) */
static void
datagram_report(
	LfOnlineClient *self,
	gboolean        up,
	const gchar    *why
){
	lf_online_client_send(self, LF_ONLINE_OPCODE_DATAGRAM_STATUS,
	                      g_variant_new("(us)", up ? 1u : 0u, why != NULL ? why : ""));
}

/* the gaps unit: the realm issued the channel: open the client end */
static void
handle_datagram_offer(
	LfOnlineClient *self,
	GVariant       *payload
){
	g_autoptr(GError) error = NULL;
	const gchar *identity;
	const gchar *authority;
	const gchar *certificate;
	gchar *key;
	gint64 expires;
	guint16 port;
	guint8 family;

	g_variant_get(payload, "(q&s&s&ssxy)", &port, &identity, &authority, &certificate, &key, &expires, &family);
	(void)expires;
	g_clear_pointer(&self->datagram, lf_datagram_end_free);
	self->datagram_reported = FALSE;
	if (port != 0 && self->want_datagrams && self->host != NULL &&
	    g_strcmp0(identity, LF_ONLINE_DATAGRAM_IDENTITY) == 0)
		self->datagram = lf_datagram_end_new_client(self->host, port, family, authority, certificate, key, &error);
	/* the private key's text is a secret: wiped before it is freed */
	memset(key, 0, strlen(key));
	g_free(key);
	if (port == 0)
		return;
	if (self->datagram == NULL) {
		g_debug("online client: no datagram channel: %s",
		        error != NULL ? error->message : "not wanted or a foreign identity");
		datagram_report(self, FALSE, error != NULL ? error->message : "refused");
		return;
	}
	self->datagram_keepalive_us = g_get_monotonic_time();
}

/* the gaps unit: the handshake, the states that came, the keep-alive and
 * the fall back to TLS; never blocks */
static void
datagram_iterate(
	LfOnlineClient *self,
	gint64          now
){
	g_autoptr(GError) error = NULL;
	LfDatagramState state;

	if (self->datagram == NULL)
		return;
	state = lf_datagram_end_advance(self->datagram, &error);
	if (state == LF_DATAGRAM_UP && !self->datagram_reported) {
		self->datagram_reported = TRUE;
		self->datagram_up_us = now;
		self->datagram_handshake_ms = (gint)(lf_datagram_end_get_handshake_us(self->datagram) / 1000);
		datagram_report(self, TRUE, "up");
	}
	while (state == LF_DATAGRAM_UP) {
		g_autoptr(GBytes) frame = NULL;
		g_autoptr(GVariant) payload = NULL;
		g_autoptr(GError) bad = NULL;
		guint opcode;
		guint64 sequence;

		frame = lf_datagram_end_receive(self->datagram);
		if (frame == NULL)
			break;
		payload = lf_online_decode(frame, FALSE, &opcode, &sequence, &bad);
		/* only room state travels here; an older one than the last is stale */
		if (payload == NULL || opcode != LF_ONLINE_OPCODE_STATE || sequence <= self->datagram_in_sequence) {
			g_debug("online client: datagram dropped: %s", bad != NULL ? bad->message : "stale");
			continue;
		}
		self->datagram_in_sequence = sequence;
		self->datagram_states++;
		if (self->state == LF_ONLINE_STATE_ONLINE)
			handle_state(self, payload);
		state = lf_datagram_end_get_state(self->datagram);
	}
	state = lf_datagram_end_get_state(self->datagram);
	if (state == LF_DATAGRAM_UP) {
		gint64 last;

		/* a keep-alive holds the NAT's mapping; the realm reads and drops it */
		if (now - self->datagram_keepalive_us >= LF_DATAGRAM_KEEPALIVE_US) {
			g_autoptr(GBytes) ping = g_bytes_new_static("k", 1);

			self->datagram_keepalive_us = now;
			lf_datagram_end_send(self->datagram, ping);
		}
		/* starved: the realm sends a state at least every second */
		last = MAX(lf_datagram_end_get_last_receive_us(self->datagram), self->datagram_up_us);
		if (now - last > LF_DATAGRAM_STARVED_US) {
			g_clear_pointer(&self->datagram, lf_datagram_end_free);
			datagram_report(self, FALSE, "no state over the datagram channel");
		}
		return;
	}
	if (state == LF_DATAGRAM_FAILED) {
		g_debug("online client: datagram channel failed: %s", error != NULL ? error->message : "");
		g_clear_pointer(&self->datagram, lf_datagram_end_free);
		datagram_report(self, FALSE, error != NULL ? error->message : "the datagram channel failed");
	}
}

/* the ids a page added and removed (the replica has no iterator) */
static void
track_entities(
	LfOnlineClient *self,
	GVariant       *page
){
	g_autoptr(GVariant) updates = NULL;
	g_autoptr(GVariant) removed = NULL;
	GVariantIter iter;
	guint64 id;
	gsize i;
	gsize n;

	updates = g_variant_get_child_value(page, 1);
	n = g_variant_n_children(updates);
	for (i = 0; i < n; i++) {
		g_variant_get_child(updates, i, "(ttddd@ay)", &id, NULL, NULL, NULL, NULL, NULL);
		g_hash_table_add(self->known, g_memdup2(&id, sizeof(id)));
	}
	removed = g_variant_get_child_value(page, 2);
	g_variant_iter_init(&iter, removed);
	while (g_variant_iter_next(&iter, "t", &id))
		g_hash_table_remove(self->known, &id);
}

static void
handle_state(
	LfOnlineClient *self,
	GVariant       *payload
){
	g_autoptr(GError) error = NULL;
	g_autoptr(GVariant) page = NULL;
	guint64 ack;
	gdouble x;
	gdouble y;
	gdouble z;
	const gchar *room;

	g_variant_get(payload, "(tddd&sm@(ta(ttddday)at))", &ack, &x, &y, &z, &room, &page);

	/* replication: apply atomically, then acknowledge */
	if (page != NULL && self->replica != NULL) {
		guint64 sequence;

		g_variant_get_child(page, 0, "t", &sequence);
		if (lrg_mmo_replica_apply(self->replica, self->stream, page, &error)) {
			track_entities(self, page);
			lf_online_client_send(self, LF_ONLINE_OPCODE_ACK, g_variant_new("(t)", sequence));
		} else
			g_debug("online client: page %" G_GUINT64_FORMAT ": %s", sequence, error->message);
		g_clear_error(&error);
	}
	self->last_state_us = g_get_monotonic_time();

	/* the player's own position: only for the room it entered */
	if (self->room == NULL || g_strcmp0(room, self->room) != 0)
		return;
	self->server_pos[0] = x;
	self->server_pos[1] = y;
	self->server_pos[2] = z;
	self->server_ack = ack;
	self->have_server_position = TRUE;
	if (self->prediction != NULL &&
	    !lrg_mmo_prediction_reconcile(self->prediction, ack, x, y, z, &error))
		g_debug("online client: reconcile at %" G_GUINT64_FORMAT ": %s", ack, error->message);
}

/*
 * missing_mods:
 * The requirements of @manifest the game's client mods do not meet, as
 * "id (VERSION or newer; you have OLD)" items, or NULL when all are met.
 */
static gchar *
missing_mods(
	GVariant   *manifest,
	GHashTable *local
){
	g_autoptr(GVariant) mods = NULL;
	g_autoptr(GString) out = NULL;
	g_autoptr(GHashTable) seen = NULL;
	gsize i;

	out = g_string_new(NULL);
	seen = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	mods = g_variant_get_child_value(manifest, 0);
	for (i = 0; i < g_variant_n_children(mods); i++) {
		g_autofree const gchar **required = NULL;
		const gchar *server_mod;
		gsize j;

		g_variant_get_child(mods, i, "(&s&s&s^a&s)", &server_mod, NULL, NULL, &required);
		for (j = 0; required != NULL && required[j] != NULL; j++) {
			g_autofree gchar *id = NULL;
			g_autofree gchar *min = NULL;
			const gchar *have;

			if (!lf_online_mod_requirement_parse(required[j], &id, &min) ||
			    g_hash_table_contains(seen, id))
				continue;
			have = (const gchar *)g_hash_table_lookup(local, id);
			if (have != NULL && (min == NULL || lf_online_mod_version_compare(have, min) >= 0))
				continue;
			g_hash_table_add(seen, g_strdup(id));
			if (out->len > 0)
				g_string_append(out, ", ");
			if (have == NULL && min == NULL)
				g_string_append(out, id);
			else if (have == NULL)
				g_string_append_printf(out, "%s %s or newer", id, min);
			else
				g_string_append_printf(out, "%s %s or newer (you have %s)", id, min, have);
		}
	}
	return out->len > 0 ? g_strdup(out->str) : NULL;
}

/* M16 (U16.5): the server's mod manifest, before the welcome */
static void
handle_mods(
	LfOnlineClient *self,
	GVariant       *payload
){
	g_autofree gchar *missing = NULL;

	g_clear_pointer(&self->manifest, g_variant_unref);
	self->manifest = g_variant_ref(payload);
	if (self->local_mods == NULL)
		return;
	missing = missing_mods(payload, self->local_mods);
	if (missing != NULL) {
		g_autofree gchar *text = NULL;

		/* a clear refusal of our own: the server is left at once */
		text = g_strdup_printf("this server needs client mods you do not have: %s", missing);
		g_message("online client: %s", text);
		fail(self, LF_ONLINE_STATE_REFUSED, LF_ONLINE_REFUSAL_CLIENT_MODS, text);
	}
}

static void
on_message(
	LrgNetClient  *net,
	LrgNetMessage *message,
	gpointer       user_data
){
	LfOnlineClient *self;
	g_autoptr(GVariant) payload = NULL;
	g_autoptr(GError) error = NULL;
	GBytes *frame;
	guint opcode;
	guint64 sequence;

	(void)net;
	self = LF_ONLINE_CLIENT(user_data);
	if (lrg_net_message_get_message_type(message) != LRG_NET_MESSAGE_TYPE_DATA)
		return;
	frame = lrg_net_message_get_payload(message);
	if (frame == NULL)
		return;
	payload = lf_online_decode(frame, FALSE, &opcode, &sequence, &error);
	if (payload == NULL || sequence <= self->in_sequence) {
		/* a broken server is left, not trusted */
		fail(self, LF_ONLINE_STATE_FAILED, LF_ONLINE_REFUSAL_PROTOCOL,
		     error != NULL ? error->message : "the server repeated a message");
		return;
	}
	self->in_sequence = sequence;

	switch ((LfOnlineOpcode)opcode) {
	case LF_ONLINE_OPCODE_WELCOME:
		if (self->state == LF_ONLINE_STATE_AUTHENTICATING)
			handle_welcome(self, payload);
		break;
	case LF_ONLINE_OPCODE_REFUSE: {
		guint32 reason;
		const gchar *text;
		const gchar *version;
		guint32 protocol;

		g_variant_get(payload, "(u&s&su)", &reason, &text, &version, &protocol);
		(void)protocol;
		g_free(self->server_version);
		self->server_version = g_strdup(version);
		fail(self, LF_ONLINE_STATE_REFUSED, (LfOnlineRefusal)reason, text);
		break;
	}
	case LF_ONLINE_OPCODE_STATE:
		if (self->state == LF_ONLINE_STATE_ONLINE)
			handle_state(self, payload);
		break;
	case LF_ONLINE_OPCODE_DATAGRAM_OFFER:
		/* the gaps unit */
		if (self->state == LF_ONLINE_STATE_ONLINE)
			handle_datagram_offer(self, payload);
		break;
	case LF_ONLINE_OPCODE_PONG: {
		gint64 sent;
		gint64 server_time;

		g_variant_get(payload, "(xx)", &sent, &server_time);
		(void)server_time;
		if (sent > 0 && sent <= g_get_monotonic_time())
			self->latency_ms = (gint)((g_get_monotonic_time() - sent) / 1000);
		break;
	}
	case LF_ONLINE_OPCODE_NOTICE: {
		guint32 kind;
		const gchar *text;

		g_variant_get(payload, "(u&s)", &kind, &text);
		/* U16.2: notices also go to the chat log */
		if (text[0] != '\0')
			lf_online_presence_add_system_line(self->presence, text);
		g_signal_emit(self, signals[SIGNAL_NOTICE], 0, (gint)kind, text);
		break;
	}
	case LF_ONLINE_OPCODE_CHAT_LINE:
	case LF_ONLINE_OPCODE_EMOTE_SHOWN:
	case LF_ONLINE_OPCODE_ROLL_RESULT:
	case LF_ONLINE_OPCODE_ROSTER:
	case LF_ONLINE_OPCODE_PRESENCE:
	case LF_ONLINE_OPCODE_FRIENDS:
	case LF_ONLINE_OPCODE_SOCIAL_EVENT:
	/* M21 integration: another player's worn looks */
	case LF_ONLINE_OPCODE_PEER_LOOKS:
	/* the gaps unit (G4): a chat line with item links */
	case LF_ONLINE_OPCODE_CHAT_LINKED_LINE:
		/* U16.2: presence, only while logged in */
		if (self->state == LF_ONLINE_STATE_ONLINE)
			lf_online_presence_handle(self->presence, opcode, payload);
		break;
	/* M16 (U16.5): server-side mods */
	case LF_ONLINE_OPCODE_MODS:
		if (self->state == LF_ONLINE_STATE_AUTHENTICATING || self->state == LF_ONLINE_STATE_ONLINE)
			handle_mods(self, payload);
		break;
	case LF_ONLINE_OPCODE_RULE_RESULT: {
		guint64 id;

		g_variant_get_child(payload, 0, "t", &id);
		if (id != 0 && id == self->rule_waiting) {
			g_clear_pointer(&self->rule_answer, g_variant_unref);
			self->rule_answer = g_variant_ref(payload);
		} else if (id != 0 && g_hash_table_contains(self->rule_async, &id)) {
			g_autoptr(GVariant) value = NULL;
			const gchar *key;
			gboolean decided;

			/* the gaps unit: a background answer serves the next same formula */
			key = (const gchar *)g_hash_table_lookup(self->rule_async, &id);
			g_variant_get(payload, "(tbv)", NULL, &decided, &value);
			if (decided)
				rule_cache_store(self, key, value);
			g_hash_table_remove(self->rule_asking, key);
			g_hash_table_remove(self->rule_async, &id);
		}
		break;
	}
	case LF_ONLINE_OPCODE_COMMAND_RESULT: {
		guint64 id;
		gboolean ok;
		const gchar *text;

		g_variant_get(payload, "(tb&s)", &id, &ok, &text);
		g_signal_emit(self, signals[SIGNAL_COMMAND_RESULT], 0, id, ok, text);
		break;
	}
	case LF_ONLINE_OPCODE_HELLO:
	case LF_ONLINE_OPCODE_INPUT:
	case LF_ONLINE_OPCODE_ENTER:
	case LF_ONLINE_OPCODE_ACK:
	case LF_ONLINE_OPCODE_PING:
	case LF_ONLINE_OPCODE_BYE:
	case LF_ONLINE_OPCODE_COMMAND:
	case LF_ONLINE_OPCODE_RULE:
	case LF_ONLINE_OPCODE_TRADE:
	case LF_ONLINE_OPCODE_MARKET:
	case LF_ONLINE_OPCODE_CRAFT:
	case LF_ONLINE_OPCODE_ESTATE:
		break;
	default:
		/* the later units' messages (U16.3 groups): validated, then
		 * handed to whoever listens, only while online */
		if (self->state == LF_ONLINE_STATE_ONLINE)
			g_signal_emit(self, signals[SIGNAL_MESSAGE], 0, opcode, payload);
		break;
	}
}

static void
on_disconnected(
	LrgNetClient *net,
	const gchar  *reason,
	gpointer      user_data
){
	LfOnlineClient *self;

	(void)net;
	self = LF_ONLINE_CLIENT(user_data);
	if (self->state == LF_ONLINE_STATE_REFUSED || self->state == LF_ONLINE_STATE_OFFLINE)
		return;
	fail(self, LF_ONLINE_STATE_FAILED, LF_ONLINE_REFUSAL_SERVER_ERROR,
	     reason != NULL ? reason : "the connection closed");
}

/* ------------------------------------------------------------------ */
/* Connecting                                                         */

typedef struct {
	LrgNetClient *net;
	guint         attempt;
} ConnectData;

static void
connect_data_free(gpointer data)
{
	ConnectData *connect;

	connect = (ConnectData *)data;
	g_clear_object(&connect->net);
	g_free(connect);
}

/* on the worker: the blocking TCP connect and TLS handshake */
static void
connect_thread(
	GTask        *task,
	gpointer      source,
	gpointer      task_data,
	GCancellable *cancellable
){
	ConnectData *connect;
	GError *error;

	(void)source;
	(void)cancellable;
	connect = (ConnectData *)task_data;
	error = NULL;
	if (lrg_net_client_connect(connect->net, &error))
		g_task_return_boolean(task, TRUE);
	else
		g_task_return_error(task, error);
}

static void
connect_done(
	GObject      *source,
	GAsyncResult *result,
	gpointer      user_data
){
	LfOnlineClient *self;
	ConnectData *connect;
	g_autoptr(GError) error = NULL;
	gboolean ok;

	(void)user_data;
	self = LF_ONLINE_CLIENT(source);
	connect = (ConnectData *)g_task_get_task_data(G_TASK(result));
	ok = g_task_propagate_boolean(G_TASK(result), &error);

	/* a stale attempt (disconnected meanwhile) closes its own socket */
	if (connect->attempt != self->attempt || self->state != LF_ONLINE_STATE_CONNECTING) {
		if (ok)
			lrg_net_client_disconnect(connect->net);
		return;
	}
	if (!ok) {
		fail(self, LF_ONLINE_STATE_FAILED, LF_ONLINE_REFUSAL_SERVER_ERROR, error->message);
		return;
	}

	/* the main context owns the connection from here on */
	self->net = (LrgNetClient *)g_object_ref(connect->net);
	g_signal_connect(self->net, "message-received", G_CALLBACK(on_message), self);
	g_signal_connect(self->net, "disconnected", G_CALLBACK(on_disconnected), self);

	set_state(self, LF_ONLINE_STATE_AUTHENTICATING);
	lf_online_client_send(self, LF_ONLINE_OPCODE_HELLO,
	                      g_variant_new("(usyssss)", (guint32)self->protocol, self->version,
	                                    (guint8)self->mode,
	                                    self->account_request != NULL ? self->account_request : "",
	                                    self->secret != NULL ? self->secret : "",
	                                    self->display_request != NULL ? self->display_request : "",
	                                    self->profile != NULL ? self->profile : ""));
	wipe(&self->secret);
	poll_net(self);
}

gboolean
lf_online_client_connect(
	LfOnlineClient *self,
	const gchar    *host,
	guint           port,
	LfOnlineMode    mode,
	const gchar    *account,
	const gchar    *secret,
	const gchar    *display_name,
	const gchar    *profile
){
	g_autoptr(GTask) task = NULL;
	ConnectData *connect;

	g_return_val_if_fail(LF_IS_ONLINE_CLIENT(self), FALSE);
	g_return_val_if_fail(host != NULL, FALSE);

	if (self->state == LF_ONLINE_STATE_CONNECTING ||
	    self->state == LF_ONLINE_STATE_AUTHENTICATING ||
	    self->state == LF_ONLINE_STATE_ONLINE)
		return FALSE;

	close_connection(self);
	/* U16.2: the old roster and friends go; the chat log stays */
	lf_online_presence_reset(self->presence);
	self->attempt++;
	self->mode = mode;
	/* the gaps unit: the datagram channel goes to the same host */
	g_free(self->host);
	self->host = g_strdup(host);
	g_free(self->account_request);
	self->account_request = g_strdup(account);
	self->secret = g_strdup(secret);
	g_free(self->display_request);
	self->display_request = g_strdup(display_name);
	g_free(self->profile);
	self->profile = g_strdup(profile);
	g_clear_pointer(&self->refusal_message, g_free);
	g_clear_pointer(&self->manifest, g_variant_unref);
	self->out_sequence = 0;
	self->in_sequence = 0;
	self->input_sequence = 0;
	self->entity_id = 0;
	self->latency_ms = -1;

	/* a fresh replica per connection: the stream names the attempt */
	g_free(self->stream);
	self->stream = g_strdup_printf("%s:%u#%u", host, port != 0 ? port : LF_ONLINE_DEFAULT_PORT,
	                               self->attempt);
	self->replica = lrg_mmo_replica_new(REPLICA_CAPACITY);
	lrg_mmo_replica_reset(self->replica, self->stream);

	connect = g_new0(ConnectData, 1);
	connect->attempt = self->attempt;
	connect->net = lrg_net_client_new(host, port != 0 ? port : LF_ONLINE_DEFAULT_PORT);
	lrg_net_client_set_timeout(connect->net, CONNECT_TIMEOUT_MS);
	if (!self->plaintext) {
		lrg_net_client_set_tls(connect->net, TRUE);
		if (self->trust != NULL)
			lrg_net_client_set_tls_database(connect->net, self->trust);
	}
	set_state(self, LF_ONLINE_STATE_CONNECTING);

	task = g_task_new(self, NULL, connect_done, NULL);
	g_task_set_task_data(task, connect, connect_data_free);
	g_task_run_in_thread(task, connect_thread);
	return TRUE;
}

void
lf_online_client_disconnect(LfOnlineClient *self)
{
	g_return_if_fail(LF_IS_ONLINE_CLIENT(self));

	if (self->net != NULL && self->state == LF_ONLINE_STATE_ONLINE) {
		gint i;

		lf_online_client_send(self, LF_ONLINE_OPCODE_BYE, g_variant_new("()"));
		/* a few polls so the goodbye leaves before the socket closes */
		for (i = 0; i < 4; i++)
			poll_net(self);
	}
	self->attempt++;
	close_connection(self);
	wipe(&self->token);
	set_state(self, LF_ONLINE_STATE_OFFLINE);
}

/* ------------------------------------------------------------------ */
/* Playing                                                            */

gboolean
lf_online_client_enter(
	LfOnlineClient *self,
	const gchar    *room,
	gdouble         x,
	gdouble         y,
	gdouble         z,
	gdouble         yaw
){
	g_autoptr(GError) error = NULL;

	g_return_val_if_fail(LF_IS_ONLINE_CLIENT(self), FALSE);

	if (self->state != LF_ONLINE_STATE_ONLINE ||
	    !lf_online_room_key_parse(room, NULL, NULL, NULL) ||
	    !isfinite(x) || !isfinite(y) || !isfinite(z) || !isfinite(yaw))
		return FALSE;

	/* prediction restarts: the arrival is the first input of the room */
	self->input_sequence++;
	g_clear_object(&self->prediction);
	self->prediction = lrg_mmo_prediction_new(PREDICTION_CAPACITY);
	if (!lrg_mmo_prediction_push(self->prediction, self->input_sequence, x, y, z, &error)) {
		g_warning("online client: %s", error->message);
		return FALSE;
	}
	g_free(self->room);
	self->room = g_strdup(room);
	self->have_server_position = FALSE;
	self->wanted[0] = x;
	self->wanted[1] = y;
	self->wanted[2] = z;
	self->wanted_yaw = yaw;
	self->sent_yaw = yaw;
	self->have_wanted = TRUE;
	self->last_input_us = g_get_monotonic_time();
	return lf_online_client_send(self, LF_ONLINE_OPCODE_ENTER,
	                             g_variant_new("(tsdddd)", self->input_sequence, room, x, y, z, yaw));
}

void
lf_online_client_update_position(
	LfOnlineClient *self,
	gdouble         x,
	gdouble         y,
	gdouble         z,
	gdouble         yaw
){
	g_return_if_fail(LF_IS_ONLINE_CLIENT(self));

	if (!isfinite(x) || !isfinite(y) || !isfinite(z) || !isfinite(yaw))
		return;
	self->wanted[0] = x;
	self->wanted[1] = y;
	self->wanted[2] = z;
	self->wanted_yaw = yaw;
	self->have_wanted = TRUE;
}

static gboolean
predicted(
	LfOnlineClient *self,
	gdouble        *out
){
	g_autoptr(GVariant) position = NULL;

	if (self->prediction == NULL)
		return FALSE;
	position = lrg_mmo_prediction_get_position(self->prediction);
	g_variant_get(position, "(ddd)", &out[0], &out[1], &out[2]);
	return TRUE;
}

/* one input per tick: from the predicted position to the wanted one */
static void
flush_input(
	LfOnlineClient *self,
	gint64          now
){
	g_autoptr(GError) error = NULL;
	gdouble from[3];
	gdouble d[3];

	if (self->room == NULL || !self->have_wanted || now - self->last_input_us < INPUT_INTERVAL_US)
		return;
	if (!predicted(self, from))
		return;
	d[0] = self->wanted[0] - from[0];
	d[1] = self->wanted[1] - from[1];
	d[2] = self->wanted[2] - from[2];
	if (fabs(d[0]) < MOVE_EPSILON && fabs(d[1]) < MOVE_EPSILON && fabs(d[2]) < MOVE_EPSILON &&
	    fabs(self->wanted_yaw - self->sent_yaw) < 0.5)
		return;

	if (!lrg_mmo_prediction_push(self->prediction, self->input_sequence + 1, d[0], d[1], d[2],
	                             &error)) {
		/* a full buffer means the server stopped answering: wait */
		g_debug("online client: %s", error->message);
		return;
	}
	self->input_sequence++;
	self->sent_yaw = self->wanted_yaw;
	self->last_input_us = now;
	lf_online_client_send(self, LF_ONLINE_OPCODE_INPUT,
	                      g_variant_new("(tdddd)", self->input_sequence, d[0], d[1], d[2],
	                                    self->wanted_yaw));
}

void
lf_online_client_iterate(LfOnlineClient *self)
{
	gint64 now;

	g_return_if_fail(LF_IS_ONLINE_CLIENT(self));

	if (self->net == NULL)
		return;
	g_object_ref(self);
	poll_net(self);
	if (self->net != NULL && !lrg_net_client_is_connected(self->net))
		on_disconnected(self->net, "the connection closed", self);

	if (self->state == LF_ONLINE_STATE_ONLINE && self->net != NULL) {
		now = g_get_monotonic_time();
		flush_input(self, now);
		if (now - self->last_ping_us >= PING_INTERVAL_US) {
			self->last_ping_us = now;
			lf_online_client_send(self, LF_ONLINE_OPCODE_PING, g_variant_new("(x)", now));
		}
		datagram_iterate(self, now);
		poll_net(self);
	}
	g_object_unref(self);
}

gboolean
lf_online_client_get_predicted_position(
	LfOnlineClient *self,
	gdouble        *position
){
	g_return_val_if_fail(LF_IS_ONLINE_CLIENT(self), FALSE);
	g_return_val_if_fail(position != NULL, FALSE);

	if (self->state != LF_ONLINE_STATE_ONLINE)
		return FALSE;
	return predicted(self, position);
}

gboolean
lf_online_client_get_server_position(
	LfOnlineClient *self,
	gdouble        *position,
	guint64        *acknowledged
){
	g_return_val_if_fail(LF_IS_ONLINE_CLIENT(self), FALSE);
	g_return_val_if_fail(position != NULL, FALSE);

	if (!self->have_server_position)
		return FALSE;
	memcpy(position, self->server_pos, sizeof(self->server_pos));
	if (acknowledged != NULL)
		*acknowledged = self->server_ack;
	return TRUE;
}

gdouble
lf_online_client_get_correction(LfOnlineClient *self)
{
	gdouble p[3];

	g_return_val_if_fail(LF_IS_ONLINE_CLIENT(self), 0.0);

	if (!self->have_wanted || !predicted(self, p))
		return 0.0;
	return sqrt((p[0] - self->wanted[0]) * (p[0] - self->wanted[0]) +
	            (p[1] - self->wanted[1]) * (p[1] - self->wanted[1]) +
	            (p[2] - self->wanted[2]) * (p[2] - self->wanted[2]));
}

GArray *
lf_online_client_list_entities(LfOnlineClient *self)
{
	GHashTableIter iter;
	gpointer key;
	GArray *ids;

	g_return_val_if_fail(LF_IS_ONLINE_CLIENT(self), NULL);

	ids = g_array_new(FALSE, FALSE, sizeof(guint64));
	g_hash_table_iter_init(&iter, self->known);
	while (g_hash_table_iter_next(&iter, &key, NULL)) {
		guint64 id;

		id = *(guint64 *)key;
		if (id != self->entity_id)
			g_array_append_val(ids, id);
	}
	return ids;
}

gboolean
lf_online_client_get_entity(
	LfOnlineClient      *self,
	guint64              entity_id,
	LfOnlineEntityKind  *kind,
	gchar              **name,
	gdouble             *position,
	gdouble             *yaw,
	guint32             *flags
){
	g_autoptr(GVariant) current = NULL;
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GBytes) bytes = NULL;
	guint64 revision;
	gdouble x;
	gdouble y;
	gdouble z;

	g_return_val_if_fail(LF_IS_ONLINE_CLIENT(self), FALSE);

	if (self->replica == NULL)
		return FALSE;
	current = lrg_mmo_replica_lookup(self->replica, entity_id);
	if (current == NULL)
		return FALSE;
	g_variant_get(current, "(tddd@ay)", &revision, &x, &y, &z, &state);
	(void)revision;
	bytes = g_variant_get_data_as_bytes(state);
	if (!lf_online_entity_state_parse(bytes, kind, name, yaw, flags))
		return FALSE;
	if (position != NULL) {
		g_autoptr(GVariant) rendered = NULL;
		gdouble alpha;

		/* between the last two ticks, by the time since the last state */
		alpha = (gdouble)(g_get_monotonic_time() - self->last_state_us) /
		        (gdouble)INPUT_INTERVAL_US;
		alpha = CLAMP(alpha, 0.0, 1.0);
		rendered = lrg_mmo_replica_interpolate(self->replica, entity_id, alpha);
		if (rendered != NULL) {
			g_variant_get(rendered, "(ddd)", &position[0], &position[1], &position[2]);
		} else {
			position[0] = x;
			position[1] = y;
			position[2] = z;
		}
		/* G1: outside, the realm replicates in the overworld frame (interest crosses map
		 * pixels); the caller gets the position in its own room's frame */
		{
			gdouble zero[3] = { 0.0, 0.0, 0.0 };
			gdouble origin[3];

			if (lf_online_room_to_overworld(self->room, zero, origin)) {
				position[0] -= origin[0];
				position[1] -= origin[1];
				position[2] -= origin[2];
			}
		}
	}
	return TRUE;
}

/* ------------------------------------------------------------------ */
/* Accessors and life cycle                                           */

LfOnlineState
lf_online_client_get_state(LfOnlineClient *self)
{
	g_return_val_if_fail(LF_IS_ONLINE_CLIENT(self), LF_ONLINE_STATE_OFFLINE);
	return self->state;
}

LfOnlineRefusal
lf_online_client_get_refusal(
	LfOnlineClient  *self,
	const gchar    **message
){
	g_return_val_if_fail(LF_IS_ONLINE_CLIENT(self), LF_ONLINE_REFUSAL_SERVER_ERROR);
	if (message != NULL)
		*message = self->refusal_message;
	return self->refusal;
}

const gchar *
lf_online_client_get_realm_name(LfOnlineClient *self)
{
	g_return_val_if_fail(LF_IS_ONLINE_CLIENT(self), NULL);
	return self->realm_name;
}

const gchar *
lf_online_client_get_motd(LfOnlineClient *self)
{
	g_return_val_if_fail(LF_IS_ONLINE_CLIENT(self), NULL);
	return self->motd;
}

const gchar *
lf_online_client_get_account(LfOnlineClient *self)
{
	g_return_val_if_fail(LF_IS_ONLINE_CLIENT(self), NULL);
	return self->account;
}

const gchar *
lf_online_client_get_display_name(LfOnlineClient *self)
{
	g_return_val_if_fail(LF_IS_ONLINE_CLIENT(self), NULL);
	return self->display_name;
}

const gchar *
lf_online_client_get_token(LfOnlineClient *self)
{
	g_return_val_if_fail(LF_IS_ONLINE_CLIENT(self), NULL);
	return self->token;
}

gint64
lf_online_client_get_token_expires(LfOnlineClient *self)
{
	g_return_val_if_fail(LF_IS_ONLINE_CLIENT(self), 0);
	return self->token_expires;
}

gboolean
lf_online_client_is_guest(LfOnlineClient *self)
{
	g_return_val_if_fail(LF_IS_ONLINE_CLIENT(self), FALSE);
	return self->guest;
}

guint64
lf_online_client_get_entity_id(LfOnlineClient *self)
{
	g_return_val_if_fail(LF_IS_ONLINE_CLIENT(self), 0);
	return self->entity_id;
}

const gchar *
lf_online_client_get_room(LfOnlineClient *self)
{
	g_return_val_if_fail(LF_IS_ONLINE_CLIENT(self), NULL);
	return self->room;
}

const gchar *
lf_online_client_get_server_version(LfOnlineClient *self)
{
	g_return_val_if_fail(LF_IS_ONLINE_CLIENT(self), NULL);
	return self->server_version;
}

gint
lf_online_client_get_latency(LfOnlineClient *self)
{
	g_return_val_if_fail(LF_IS_ONLINE_CLIENT(self), -1);
	return self->latency_ms;
}

LfOnlineClient *
lf_online_client_new(void)
{
	return (LfOnlineClient *)g_object_new(LF_TYPE_ONLINE_CLIENT, NULL);
}

gboolean
lf_online_client_set_trust_file(
	LfOnlineClient  *self,
	const gchar     *ca_path,
	GError         **error
){
	GTlsDatabase *database;

	g_return_val_if_fail(LF_IS_ONLINE_CLIENT(self), FALSE);

	if (ca_path == NULL || ca_path[0] == '\0') {
		g_clear_object(&self->trust);
		return TRUE;
	}
	database = lf_online_tls_load_trust(ca_path, error);
	if (database == NULL)
		return FALSE;
	g_clear_object(&self->trust);
	self->trust = database;
	return TRUE;
}

void
lf_online_client_set_plaintext(
	LfOnlineClient *self,
	gboolean        plaintext
){
	g_return_if_fail(LF_IS_ONLINE_CLIENT(self));
	self->plaintext = plaintext;
}

void
lf_online_client_set_version(
	LfOnlineClient *self,
	const gchar    *version,
	guint           protocol
){
	g_return_if_fail(LF_IS_ONLINE_CLIENT(self));
	g_return_if_fail(version != NULL);

	g_free(self->version);
	self->version = g_strdup(version);
	self->protocol = protocol;
}

static void
lf_online_client_dispose(GObject *object)
{
	LfOnlineClient *self;

	self = LF_ONLINE_CLIENT(object);
	self->attempt++;
	close_connection(self);
	if (self->stale_net != NULL)
		release_net(g_steal_pointer(&self->stale_net));
	g_clear_object(&self->trust);
	g_clear_object(&self->presence);
	G_OBJECT_CLASS(lf_online_client_parent_class)->dispose(object);
}

static void
lf_online_client_finalize(GObject *object)
{
	LfOnlineClient *self;

	self = LF_ONLINE_CLIENT(object);
	wipe(&self->token);
	wipe(&self->secret);
	g_free(self->version);
	g_free(self->host);
	g_clear_pointer(&self->datagram, lf_datagram_end_free);
	g_clear_pointer(&self->rule_cache, g_hash_table_unref);
	g_clear_pointer(&self->rule_async, g_hash_table_unref);
	g_clear_pointer(&self->rule_asking, g_hash_table_unref);
	g_free(self->account_request);
	g_free(self->display_request);
	g_free(self->profile);
	g_free(self->realm_name);
	g_free(self->motd);
	g_free(self->account);
	g_free(self->display_name);
	g_free(self->server_version);
	g_free(self->refusal_message);
	g_free(self->stream);
	g_free(self->room);
	g_clear_pointer(&self->known, g_hash_table_unref);
	g_clear_pointer(&self->manifest, g_variant_unref);
	g_clear_pointer(&self->local_mods, g_hash_table_unref);
	g_clear_pointer(&self->rule_handlers, g_array_unref);

	G_OBJECT_CLASS(lf_online_client_parent_class)->finalize(object);
}

static void
lf_online_client_class_init(LfOnlineClientClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_online_client_dispose;
	object_class->finalize = lf_online_client_finalize;

	/* LfOnlineClient::state-changed (gint LfOnlineState) */
	signals[SIGNAL_STATE_CHANGED] = g_signal_new("state-changed", G_TYPE_FROM_CLASS(klass),
		G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 1, G_TYPE_INT);
	/* LfOnlineClient::notice (gint LfOnlineNoticeKind, text) */
	signals[SIGNAL_NOTICE] = g_signal_new("notice", G_TYPE_FROM_CLASS(klass),
		G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 2, G_TYPE_INT, G_TYPE_STRING);
	/* LfOnlineClient::message (guint opcode, GVariant payload): U16.3 */
	signals[SIGNAL_MESSAGE] = g_signal_new("message", G_TYPE_FROM_CLASS(klass),
		G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 2, G_TYPE_UINT, G_TYPE_VARIANT);
	/* LfOnlineClient::command-result (guint64 request id, gboolean ok, text) */
	signals[SIGNAL_COMMAND_RESULT] = g_signal_new("command-result", G_TYPE_FROM_CLASS(klass),
		G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 3, G_TYPE_UINT64, G_TYPE_BOOLEAN,
		G_TYPE_STRING);
}

static void
lf_online_client_init(LfOnlineClient *self)
{
	self->version = g_strdup(LF_VERSION_STRING);
	self->protocol = LF_ONLINE_PROTOCOL_VERSION;
	self->state = LF_ONLINE_STATE_OFFLINE;
	self->latency_ms = -1;
	self->known = g_hash_table_new_full(g_int64_hash, g_int64_equal, g_free, NULL);
	self->rule_handlers = g_array_new(FALSE, FALSE, sizeof(guint));
	self->rule_timeout_ms = LF_ONLINE_RULE_TIMEOUT_MS;
	self->presence = lf_online_presence_new(self);
	self->datagram_handshake_ms = -1;
	self->rule_cache = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, rule_cached_free);
	self->rule_async = g_hash_table_new_full(g_int64_hash, g_int64_equal, g_free, g_free);
	self->rule_asking = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
}

LfOnlinePresence *
lf_online_client_get_presence(LfOnlineClient *self)
{
	g_return_val_if_fail(LF_IS_ONLINE_CLIENT(self), NULL);
	return self->presence;
}

/* ------------------------------------------------------------------ */
/* M16 (U16.5): server-side mods                                      */

void
lf_online_client_set_local_mods(
	LfOnlineClient     *self,
	const gchar *const *ids,
	const gchar *const *versions
){
	guint i;

	g_return_if_fail(LF_IS_ONLINE_CLIENT(self));

	g_clear_pointer(&self->local_mods, g_hash_table_unref);
	if (ids == NULL)
		return;
	self->local_mods = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
	for (i = 0; ids[i] != NULL; i++)
		g_hash_table_replace(self->local_mods, g_strdup(ids[i]),
		                     g_strdup(versions != NULL && versions[i] != NULL ? versions[i] : "0"));
}

GVariant *
lf_online_client_get_manifest(LfOnlineClient *self)
{
	g_return_val_if_fail(LF_IS_ONLINE_CLIENT(self), NULL);
	return self->manifest;
}

/* the strings of child @index of the manifest ("as" or the names of "a(ss)") */
static gchar **
manifest_names(
	LfOnlineClient *self,
	gsize           index
){
	g_autoptr(GVariant) list = NULL;
	GPtrArray *out;
	gsize i;

	out = g_ptr_array_new();
	if (self->manifest != NULL) {
		list = g_variant_get_child_value(self->manifest, index);
		for (i = 0; i < g_variant_n_children(list); i++) {
			g_autoptr(GVariant) item = NULL;
			g_autoptr(GVariant) first = NULL;

			item = g_variant_get_child_value(list, i);
			if (g_variant_is_of_type(item, G_VARIANT_TYPE_STRING)) {
				g_ptr_array_add(out, g_variant_dup_string(item, NULL));
			} else {
				first = g_variant_get_child_value(item, 0);
				g_ptr_array_add(out, g_variant_dup_string(first, NULL));
			}
		}
	}
	g_ptr_array_add(out, NULL);
	return (gchar **)g_ptr_array_free(out, FALSE);
}

gchar **
lf_online_client_list_server_mods(LfOnlineClient *self)
{
	g_return_val_if_fail(LF_IS_ONLINE_CLIENT(self), NULL);
	return manifest_names(self, 0);
}

gchar **
lf_online_client_list_rules(LfOnlineClient *self)
{
	g_return_val_if_fail(LF_IS_ONLINE_CLIENT(self), NULL);
	return manifest_names(self, 1);
}

gchar **
lf_online_client_list_commands(LfOnlineClient *self)
{
	g_return_val_if_fail(LF_IS_ONLINE_CLIENT(self), NULL);
	return manifest_names(self, 2);
}

guint64
lf_online_client_send_command(
	LfOnlineClient *self,
	const gchar    *line
){
	guint64 id;

	g_return_val_if_fail(LF_IS_ONLINE_CLIENT(self), 0);
	g_return_val_if_fail(line != NULL, 0);

	if (self->state != LF_ONLINE_STATE_ONLINE)
		return 0;
	while (*line == '/')
		line++;
	id = ++self->next_request;
	if (!lf_online_client_send(self, LF_ONLINE_OPCODE_COMMAND, g_variant_new("(ts)", id, line)))
		return 0;
	return id;
}

void
lf_online_client_set_rule_timeout(
	LfOnlineClient *self,
	guint           timeout_ms
){
	g_return_if_fail(LF_IS_ONLINE_CLIENT(self));
	/* the gaps unit: 0 never waits (the background questions) */
	self->rule_timeout_ms = MIN(timeout_ms, 10000u);
}

guint64
lf_online_client_get_rule_timeouts(LfOnlineClient *self)
{
	g_return_val_if_fail(LF_IS_ONLINE_CLIENT(self), 0);
	return self->rule_timeouts;
}

gboolean
lf_online_client_evaluate_rule(
	LfOnlineClient  *self,
	const gchar     *hook,
	GVariant        *fields,
	GVariant       **value,
	GError         **error
){
	g_autoptr(GVariant) owned = NULL;
	g_autoptr(GVariant) answer = NULL;
	g_autoptr(GVariant) result = NULL;
	gboolean decided;
	gint64 deadline;
	guint64 id;

	g_return_val_if_fail(LF_IS_ONLINE_CLIENT(self), FALSE);
	g_return_val_if_fail(fields != NULL, FALSE);
	g_return_val_if_fail(value != NULL, FALSE);

	*value = NULL;
	owned = g_variant_ref_sink(fields);
	if (self->state != LF_ONLINE_STATE_ONLINE || self->net == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED, "not online");
		return FALSE;
	}
	if (self->rule_waiting != 0) {
		/* a rule inside a rule's wait (a handler re-entered): answer locally */
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "a rule is being asked already");
		return FALSE;
	}
	id = ++self->next_request;
	if (!lf_online_client_send(self, LF_ONLINE_OPCODE_RULE,
	                           g_variant_new("(ts@a{sv})", id, hook, owned))) {
		g_set_error(error, LF_ERROR, LF_ERROR_IO, "%s: the request was not sent", hook);
		return FALSE;
	}

	/*
	 * The answer is waited for here, reading only this connection: the
	 * formula needs its value now.  The wait is bounded by the rule
	 * timeout; the classic value stands when it runs out.
	 */
	g_object_ref(self);
	self->rule_waiting = id;
	g_clear_pointer(&self->rule_answer, g_variant_unref);
	deadline = g_get_monotonic_time() + (gint64)self->rule_timeout_ms * G_TIME_SPAN_MILLISECOND;
	while (self->rule_answer == NULL && self->net != NULL &&
	       self->state == LF_ONLINE_STATE_ONLINE && g_get_monotonic_time() < deadline) {
		poll_net(self);
		if (self->rule_answer == NULL)
			g_usleep(200);
	}
	self->rule_waiting = 0;
	answer = g_steal_pointer(&self->rule_answer);
	g_object_unref(self);

	if (answer == NULL) {
		self->rule_timeouts++;
		g_set_error(error, LF_ERROR, LF_ERROR_IO, "%s: no answer from the server in %u ms", hook,
		            self->rule_timeout_ms);
		return FALSE;
	}
	g_variant_get(answer, "(tbv)", NULL, &decided, &result);
	if (!decided) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "the server does not decide %s", hook);
		return FALSE;
	}
	*value = g_steal_pointer(&result);
	return TRUE;
}

typedef struct {
	GWeakRef  client;
	gchar    *hook;
} RuleBinding;

static void
rule_binding_free(gpointer data)
{
	RuleBinding *binding;

	binding = (RuleBinding *)data;
	g_weak_ref_clear(&binding->client);
	g_free(binding->hook);
	g_free(binding);
}

/*
 * on_rule:
 * A formula of the game asks the server for its value: the event's
 * scalar fields travel (strings cut to their limit, objects left out)
 * and "value" comes back.  Any failure leaves the local value.
 */
/*
 * object_facts:
 * The gaps unit: what a rule may know of an entity or an item the event
 * holds, as a structured field (a{sv} of scalars; the realm's mods read
 * them as "KEY-name", "KEY-level", ...); NULL for anything else.
 */
static GVariant *
object_facts(gpointer object)
{
	GVariantDict dict;

	if (object == NULL)
		return NULL;
	if (LF_IS_ENTITY(object)) {
		LfEntity *entity;
		const gchar *name;

		entity = LF_ENTITY(object);
		name = lf_entity_get_name(entity);
		g_variant_dict_init(&dict, NULL);
		if (name != NULL && strlen(name) <= 256 && g_utf8_validate(name, -1, NULL))
			g_variant_dict_insert(&dict, "name", "s", name);
		g_variant_dict_insert(&dict, "kind", "s",
		                      lf_enum_to_nick(LF_TYPE_ENTITY_KIND, (gint)lf_entity_get_kind(entity)));
		g_variant_dict_insert(&dict, "level", "x", (gint64)lf_entity_get_level(entity));
		g_variant_dict_insert(&dict, "health", "x", (gint64)lf_entity_get_health(entity));
		g_variant_dict_insert(&dict, "max-health", "x", (gint64)lf_entity_get_max_health(entity));
		return g_variant_dict_end(&dict);
	}
	if (LF_IS_ITEM(object)) {
		g_autofree gchar *name = NULL;
		LfItem *item;

		item = LF_ITEM(object);
		name = lf_item_get_name(item);
		g_variant_dict_init(&dict, NULL);
		if (name != NULL && strlen(name) <= 256 && g_utf8_validate(name, -1, NULL))
			g_variant_dict_insert(&dict, "name", "s", name);
		g_variant_dict_insert(&dict, "value", "x", (gint64)lf_item_get_value(item));
		g_variant_dict_insert(&dict, "group", "x", (gint64)lf_item_get_group(item));
		g_variant_dict_insert(&dict, "tier", "s", lf_enum_to_nick(LF_TYPE_ITEM_TIER, (gint)lf_item_get_tier(item)));
		return g_variant_dict_end(&dict);
	}
	return NULL;
}

/* the realm's value into the formula's "value" field */
static void
apply_rule_value(
	LfHookEvent *event,
	GVariant    *value
){
	if (g_variant_is_of_type(value, G_VARIANT_TYPE_INT64))
		lf_hook_event_set_int(event, "value", g_variant_get_int64(value));
	else if (g_variant_is_of_type(value, G_VARIANT_TYPE_DOUBLE))
		lf_hook_event_set_double(event, "value", g_variant_get_double(value));
}

static gboolean
on_rule(
	LfHookEvent *event,
	gpointer     user_data
){
	g_autoptr(LfOnlineClient) client = NULL;
	g_autoptr(GVariant) all = NULL;
	g_autoptr(GVariant) value = NULL;
	g_autoptr(GVariant) sent = NULL;
	g_autoptr(GError) error = NULL;
	g_auto(GStrv) objects = NULL;
	g_autofree gchar *printed = NULL;
	g_autofree gchar *cache_key = NULL;
	GVariantBuilder fields;
	GVariantIter iter;
	RuleBinding *binding;
	RuleCached *cached;
	const gchar *key;
	GVariant *field;
	guint count;
	guint i;

	binding = (RuleBinding *)user_data;
	client = (LfOnlineClient *)g_weak_ref_get(&binding->client);
	if (client == NULL || client->state != LF_ONLINE_STATE_ONLINE)
		return FALSE;
	/*
	 * the gaps unit: in a realm-run room the realm simulates the room and
	 * decides its outcomes with its own rules (its mods on its own bus),
	 * so the game asks nothing there and loses no frame to it
	 */
	if (GPOINTER_TO_INT(g_object_get_data(G_OBJECT(client), LF_ONLINE_REALM_ROOM_KEY)))
		return FALSE;

	all = lf_hook_event_to_variant(event);
	g_variant_builder_init(&fields, G_VARIANT_TYPE_VARDICT);
	count = 0;
	g_variant_iter_init(&iter, all);
	while (g_variant_iter_next(&iter, "{&sv}", &key, &field)) {
		gboolean keep;

		keep = g_strcmp0(key, "hook") != 0 && count < 32 && strlen(key) <= 32;
		if (keep && g_variant_is_of_type(field, G_VARIANT_TYPE_STRING) &&
		    strlen(g_variant_get_string(field, NULL)) > 256)
			keep = FALSE;
		if (keep && g_variant_is_of_type(field, G_VARIANT_TYPE_DOUBLE) &&
		    !isfinite(g_variant_get_double(field)))
			keep = FALSE;
		if (keep) {
			g_variant_builder_add(&fields, "{sv}", key, field);
			count++;
		}
		g_variant_unref(field);
	}
	/* the gaps unit: structured fields, the facts of the entities and items the event holds */
	objects = lf_hook_event_list_object_keys(event);
	for (i = 0; objects[i] != NULL && count < 32; i++) {
		GVariant *facts;

		if (strlen(objects[i]) > 32)
			continue;
		facts = object_facts(lf_hook_event_get_object(event, objects[i]));
		if (facts != NULL) {
			g_variant_builder_add(&fields, "{sv}", objects[i], facts);
			count++;
		}
	}
	if (count < 32 && lf_hook_event_get_subject(event) != NULL) {
		GVariant *facts;

		facts = object_facts(lf_hook_event_get_subject(event));
		if (facts != NULL)
			g_variant_builder_add(&fields, "{sv}", "subject", facts);
	}
	sent = g_variant_ref_sink(g_variant_builder_end(&fields));
	printed = g_variant_print(sent, FALSE);
	cache_key = g_strdup_printf("%s|%s", binding->hook, printed);

	/* the gaps unit: the same fields lately answered: no question at all */
	cached = (RuleCached *)g_hash_table_lookup(client->rule_cache, cache_key);
	if (cached != NULL && g_get_monotonic_time() - cached->at_us < RULE_CACHE_US) {
		apply_rule_value(event, cached->value);
		return FALSE;
	}
	/*
	 * the gaps unit: online.rule-timeout 0: never wait; the question goes
	 * out in the background and its answer serves the next same formula
	 * (the last answer, however old, stands meanwhile, else the game's own)
	 */
	if (client->rule_timeout_ms == 0) {
		if (!g_hash_table_contains(client->rule_asking, cache_key)) {
			guint64 id;

			id = ++client->next_request;
			if (lf_online_client_send(client, LF_ONLINE_OPCODE_RULE,
			                          g_variant_new("(ts@a{sv})", id, binding->hook, sent))) {
				g_hash_table_insert(client->rule_async, g_memdup2(&id, sizeof(id)), g_strdup(cache_key));
				g_hash_table_add(client->rule_asking, g_strdup(cache_key));
			}
		}
		if (cached != NULL)
			apply_rule_value(event, cached->value);
		return FALSE;
	}
	if (!lf_online_client_evaluate_rule(client, binding->hook, sent, &value, &error)) {
		g_debug("online client: %s stays local: %s", binding->hook, error->message);
		return FALSE;
	}
	rule_cache_store(client, cache_key, value);
	apply_rule_value(event, value);
	return FALSE;
}

guint
lf_online_client_bind_rules(
	LfOnlineClient *self,
	LfHookBus      *bus
){
	g_auto(GStrv) rules = NULL;
	guint i;

	g_return_val_if_fail(LF_IS_ONLINE_CLIENT(self), 0);
	g_return_val_if_fail(LF_IS_HOOK_BUS(bus), 0);

	lf_online_client_unbind_rules(self);
	self->rule_bus = (LfHookBus *)g_object_ref(bus);
	rules = lf_online_client_list_rules(self);
	for (i = 0; rules[i] != NULL; i++) {
		RuleBinding *binding;
		gint point;
		guint id;

		if (!lf_online_rule_is_valid(rules[i]) ||
		    !lf_enum_from_nick(LF_TYPE_HOOK_POINT, rules[i], &point))
			continue;
		binding = g_new0(RuleBinding, 1);
		g_weak_ref_init(&binding->client, self);
		binding->hook = g_strdup(rules[i]);
		/* last: the server's word is final */
		id = lf_hook_bus_connect_full(bus, (LfHookPoint)point, LF_ONLINE_RULES_OWNER, on_rule,
		                              binding, rule_binding_free, G_MAXINT / 2);
		g_array_append_val(self->rule_handlers, id);
	}
	return self->rule_handlers->len;
}

void
lf_online_client_unbind_rules(LfOnlineClient *self)
{
	guint i;

	g_return_if_fail(LF_IS_ONLINE_CLIENT(self));

	if (self->rule_bus != NULL) {
		for (i = 0; i < self->rule_handlers->len; i++)
			lf_hook_bus_disconnect(self->rule_bus, g_array_index(self->rule_handlers, guint, i));
	}
	if (self->rule_handlers != NULL)
		g_array_set_size(self->rule_handlers, 0);
	g_clear_object(&self->rule_bus);
}

/* ------------------------------------------------------------------ */
/* The gaps unit: the datagram channel                                */

void
lf_online_client_set_datagrams(
	LfOnlineClient *self,
	gboolean        wanted
){
	g_return_if_fail(LF_IS_ONLINE_CLIENT(self));

	wanted = wanted != FALSE;
	if (self->want_datagrams == wanted)
		return;
	self->want_datagrams = wanted;
	if (self->state != LF_ONLINE_STATE_ONLINE)
		return;
	/* online already: ask now, or give the channel up */
	if (!wanted)
		g_clear_pointer(&self->datagram, lf_datagram_end_free);
	lf_online_client_send(self, LF_ONLINE_OPCODE_DATAGRAM_REQUEST, g_variant_new("(b)", wanted));
}

gboolean
lf_online_client_is_datagram_up(LfOnlineClient *self)
{
	g_return_val_if_fail(LF_IS_ONLINE_CLIENT(self), FALSE);
	return self->datagram != NULL && lf_datagram_end_get_state(self->datagram) == LF_DATAGRAM_UP;
}

guint64
lf_online_client_get_datagram_states(LfOnlineClient *self)
{
	g_return_val_if_fail(LF_IS_ONLINE_CLIENT(self), 0);
	return self->datagram_states;
}

gint
lf_online_client_get_datagram_handshake_ms(LfOnlineClient *self)
{
	g_return_val_if_fail(LF_IS_ONLINE_CLIENT(self), -1);
	return self->datagram_handshake_ms;
}
