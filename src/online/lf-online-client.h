/*
 * lf-online-client.h - the client side of librefall's online play
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M16 unit U16.1.  An #LfOnlineClient connects to a realm over TLS (the
 * blocking connect and handshake run on a worker thread; everything else
 * on the caller's main context), says hello, and then mirrors the
 * server: libregnum's LrgMmoReplica holds the authoritative entities
 * near the player (interpolated between ticks), LrgMmoPrediction keeps
 * the local player's own movement ahead of the server and replays the
 * unacknowledged inputs on every authoritative position, so a clamp or
 * a refused move shows up as a correction.  The "online" feature drives
 * it from the game loop; offline play never creates one.  See
 * docs/online/architecture.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_ONLINE_CLIENT_H
#define LF_ONLINE_CLIENT_H

#include <gio/gio.h>

#include "lf-types.h"
#include "online/lf-online-protocol.h"
#include "online/lf-online-presence.h"
#include "hooks/lf-hook-bus.h"

G_BEGIN_DECLS

/**
 * LfOnlineState:
 * @LF_ONLINE_STATE_OFFLINE: not connected (nick "offline")
 * @LF_ONLINE_STATE_CONNECTING: opening the TLS connection (nick "connecting")
 * @LF_ONLINE_STATE_AUTHENTICATING: hello sent, waiting for the welcome
 *   (nick "authenticating")
 * @LF_ONLINE_STATE_ONLINE: logged in (nick "online")
 * @LF_ONLINE_STATE_REFUSED: the server refused; see
 *   lf_online_client_get_refusal() (nick "refused")
 * @LF_ONLINE_STATE_FAILED: the connection failed or broke (nick "failed")
 *
 * Where a client is.
 */
typedef enum {
	LF_ONLINE_STATE_OFFLINE,
	LF_ONLINE_STATE_CONNECTING,
	LF_ONLINE_STATE_AUTHENTICATING,
	LF_ONLINE_STATE_ONLINE,
	LF_ONLINE_STATE_REFUSED,
	LF_ONLINE_STATE_FAILED
} LfOnlineState;

GType lf_online_state_get_type(void) G_GNUC_CONST;
#define LF_TYPE_ONLINE_STATE (lf_online_state_get_type())

/**
 * LF_ONLINE_CORRECTION_DISTANCE:
 * How far (world units) the predicted position may drift from the
 * player's own before the game moves the player to it.
 */
#define LF_ONLINE_CORRECTION_DISTANCE (0.5)

#define LF_TYPE_ONLINE_CLIENT (lf_online_client_get_type())
G_DECLARE_FINAL_TYPE(LfOnlineClient, lf_online_client, LF, ONLINE_CLIENT, GObject)

/**
 * lf_online_client_new:
 *
 * Returns: (transfer full): an offline client
 */
LfOnlineClient *
lf_online_client_new(void);

/**
 * lf_online_client_set_trust_file:
 * @self: an #LfOnlineClient
 * @ca_path: (nullable): a PEM file of trusted certificates, %NULL for
 *   the system's trust store
 * @error: return location for a #GError
 *
 * Host names are always checked; an untrusted certificate fails the
 * connection, it is never accepted silently.
 *
 * Returns: %TRUE when the file loaded
 */
gboolean
lf_online_client_set_trust_file(
	LfOnlineClient  *self,
	const gchar     *ca_path,
	GError         **error
);

/**
 * lf_online_client_set_plaintext:
 * @self: an #LfOnlineClient
 * @plaintext: %TRUE to connect without TLS (only to a development
 *   server with allow-plaintext)
 */
void
lf_online_client_set_plaintext(
	LfOnlineClient *self,
	gboolean        plaintext
);

/**
 * lf_online_client_set_version:
 * @self: an #LfOnlineClient
 * @version: the librefall version the hello announces
 * @protocol: the protocol version it announces
 *
 * Tests use it to play an older or newer client; the game never does.
 */
void
lf_online_client_set_version(
	LfOnlineClient *self,
	const gchar    *version,
	guint           protocol
);

/**
 * lf_online_client_connect:
 * @self: an #LfOnlineClient
 * @host: the server's host name (checked against its certificate)
 * @port: its port (0: %LF_ONLINE_DEFAULT_PORT)
 * @mode: how to log in
 * @account: the account id ("" for a guest)
 * @secret: the password, or the token for %LF_ONLINE_MODE_RESUME
 * @display_name: (nullable): the wanted display name
 * @profile: (nullable): the M8 profile this client plays
 *
 * Starts connecting; the state moves through connecting and
 * authenticating to online, refused or failed ("state-changed").  The
 * secret is wiped from memory once the hello is sent.
 *
 * Returns: %FALSE when a connection is already open or starting
 */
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
);

/**
 * lf_online_client_disconnect:
 * @self: an #LfOnlineClient
 *
 * Says goodbye (which also ends the session token) and closes.
 */
void
lf_online_client_disconnect(LfOnlineClient *self);

/**
 * lf_online_client_iterate:
 * @self: an #LfOnlineClient
 *
 * Reads the server's messages and sends the pending input (at most one
 * input per tick, a keep-alive ping every few seconds).  Call it every
 * frame.
 */
void
lf_online_client_iterate(LfOnlineClient *self);

/**
 * lf_online_client_enter:
 * @self: an #LfOnlineClient
 * @room: a room key (lf_online_room_key_for_world())
 * @x: arrival position X in the room's frame
 * @y: Y
 * @z: Z
 * @yaw: heading in degrees
 *
 * Tells the server the player arrived in a space and restarts
 * prediction there.
 *
 * Returns: %FALSE when not online or @room is not a room key
 */
gboolean
lf_online_client_enter(
	LfOnlineClient *self,
	const gchar    *room,
	gdouble         x,
	gdouble         y,
	gdouble         z,
	gdouble         yaw
);

/**
 * lf_online_client_update_position:
 * @self: an #LfOnlineClient
 * @x: where the player is now (room frame)
 * @y: Y
 * @z: Z
 * @yaw: heading in degrees
 *
 * The next input moves the player from its predicted position to here.
 */
void
lf_online_client_update_position(
	LfOnlineClient *self,
	gdouble         x,
	gdouble         y,
	gdouble         z,
	gdouble         yaw
);

/**
 * lf_online_client_get_predicted_position:
 * @self: an #LfOnlineClient
 * @position: (out caller-allocates) (array fixed-size=3): the predicted
 *   position: the last authoritative one plus the unacknowledged inputs
 *
 * Returns: %TRUE when online and in a room
 */
gboolean
lf_online_client_get_predicted_position(
	LfOnlineClient *self,
	gdouble        *position
);

/**
 * lf_online_client_get_server_position:
 * @self: an #LfOnlineClient
 * @position: (out caller-allocates) (array fixed-size=3): the last
 *   authoritative position
 * @acknowledged: (out) (optional): the last input the server applied
 *
 * Returns: %TRUE when a state arrived since entering the room
 */
gboolean
lf_online_client_get_server_position(
	LfOnlineClient *self,
	gdouble        *position,
	guint64        *acknowledged
);

/**
 * lf_online_client_get_correction:
 * @self: an #LfOnlineClient
 *
 * Returns: how far the predicted position is from the position given to
 *   lf_online_client_update_position() last; above
 *   %LF_ONLINE_CORRECTION_DISTANCE the server corrected the player
 */
gdouble
lf_online_client_get_correction(LfOnlineClient *self);

/**
 * lf_online_client_list_entities:
 * @self: an #LfOnlineClient
 *
 * Returns: (transfer full) (element-type guint64): the ids of the
 *   replicated entities near the player, without the player's own body
 */
GArray *
lf_online_client_list_entities(LfOnlineClient *self);

/**
 * lf_online_client_get_entity:
 * @self: an #LfOnlineClient
 * @entity_id: a replicated entity
 * @kind: (out) (optional): what it is
 * @name: (out) (optional) (transfer full): its name
 * @position: (out caller-allocates) (optional) (array fixed-size=3): its
 *   position, interpolated between the last two ticks
 * @yaw: (out) (optional): its heading
 * @flags: (out) (optional): its flags
 *
 * Returns: %TRUE when the entity is known
 */
gboolean
lf_online_client_get_entity(
	LfOnlineClient      *self,
	guint64              entity_id,
	LfOnlineEntityKind  *kind,
	gchar              **name,
	gdouble             *position,
	gdouble             *yaw,
	guint32             *flags
);

/**
 * lf_online_client_get_state:
 * @self: an #LfOnlineClient
 *
 * Returns: the connection state
 */
LfOnlineState
lf_online_client_get_state(LfOnlineClient *self);

/**
 * lf_online_client_get_refusal:
 * @self: an #LfOnlineClient
 * @message: (out) (optional) (transfer none): the server's text, or the
 *   connection error
 *
 * Returns: the reason of the last refusal (meaningful in the refused
 *   state)
 */
LfOnlineRefusal
lf_online_client_get_refusal(
	LfOnlineClient  *self,
	const gchar    **message
);

/**
 * lf_online_client_get_realm_name:
 * @self: an #LfOnlineClient
 *
 * Returns: (transfer none) (nullable): the realm's name once online
 */
const gchar *
lf_online_client_get_realm_name(LfOnlineClient *self);

/**
 * lf_online_client_get_motd:
 * @self: an #LfOnlineClient
 *
 * Returns: (transfer none) (nullable): the message of the day
 */
const gchar *
lf_online_client_get_motd(LfOnlineClient *self);

/**
 * lf_online_client_get_account:
 * @self: an #LfOnlineClient
 *
 * Returns: (transfer none) (nullable): the account the server verified
 */
const gchar *
lf_online_client_get_account(LfOnlineClient *self);

/**
 * lf_online_client_get_display_name:
 * @self: an #LfOnlineClient
 *
 * Returns: (transfer none) (nullable): the name others see
 */
const gchar *
lf_online_client_get_display_name(LfOnlineClient *self);

/**
 * lf_online_client_get_token:
 * @self: an #LfOnlineClient
 *
 * Returns: (transfer none) (nullable): the session token for
 *   %LF_ONLINE_MODE_RESUME (a secret)
 */
const gchar *
lf_online_client_get_token(LfOnlineClient *self);

/**
 * lf_online_client_get_token_expires:
 * @self: an #LfOnlineClient
 *
 * Returns: the token's expiry, Unix seconds
 */
gint64
lf_online_client_get_token_expires(LfOnlineClient *self);

/**
 * lf_online_client_is_guest:
 * @self: an #LfOnlineClient
 *
 * Returns: whether the client plays as a guest
 */
gboolean
lf_online_client_is_guest(LfOnlineClient *self);

/**
 * lf_online_client_get_entity_id:
 * @self: an #LfOnlineClient
 *
 * Returns: the player's own entity id, 0 before the welcome
 */
guint64
lf_online_client_get_entity_id(LfOnlineClient *self);

/**
 * lf_online_client_get_room:
 * @self: an #LfOnlineClient
 *
 * Returns: (transfer none) (nullable): the room the player entered
 */
const gchar *
lf_online_client_get_room(LfOnlineClient *self);

/**
 * lf_online_client_get_server_version:
 * @self: an #LfOnlineClient
 *
 * Returns: (transfer none) (nullable): the server's librefall version
 *   (from the welcome or a refusal)
 */
const gchar *
lf_online_client_get_server_version(LfOnlineClient *self);

/**
 * lf_online_client_set_datagrams:
 * @self: an #LfOnlineClient
 * @wanted: whether to ask for the datagram channel after the log-in
 *
 * The gaps unit (M16): with @wanted the client asks the realm for the
 * DTLS datagram channel of the room state once online
 * (%LF_ONLINE_OPCODE_DATAGRAM_REQUEST); the TLS stream carries
 * everything until the channel is up, and again when it fails or falls
 * silent.  Off by default.
 */
void
lf_online_client_set_datagrams(
	LfOnlineClient *self,
	gboolean        wanted
);

/**
 * lf_online_client_is_datagram_up:
 * @self: an #LfOnlineClient
 *
 * Returns: whether the datagram channel's handshake is done and the
 *   room state may arrive over it
 */
gboolean
lf_online_client_is_datagram_up(LfOnlineClient *self);

/**
 * lf_online_client_get_datagram_states:
 * @self: an #LfOnlineClient
 *
 * Returns: the room state messages this connection took from the
 *   datagram channel
 */
guint64
lf_online_client_get_datagram_states(LfOnlineClient *self);

/**
 * lf_online_client_get_datagram_handshake_ms:
 * @self: an #LfOnlineClient
 *
 * Returns: how long the datagram channel took from the offer to the end
 *   of its handshake, -1 before it was up
 */
gint
lf_online_client_get_datagram_handshake_ms(LfOnlineClient *self);

/**
 * lf_online_client_get_latency:
 * @self: an #LfOnlineClient
 *
 * Returns: the last ping's round trip in milliseconds, -1 before one
 */
gint
lf_online_client_get_latency(LfOnlineClient *self);

/**
 * lf_online_client_send_raw:
 * @self: an #LfOnlineClient
 * @frame: bytes to send as one message, unchecked
 *
 * Sends anything (tests: malformed and hostile messages).
 *
 * Returns: %TRUE when queued
 */
gboolean
lf_online_client_send_raw(
	LfOnlineClient *self,
	GBytes         *frame
);

/**
 * lf_online_client_send:
 * @self: an #LfOnlineClient
 * @opcode: an opcode
 * @payload: (transfer floating): its payload
 *
 * Sends one valid message with the next sequence (tests: floods).
 *
 * Returns: %TRUE when queued
 */
gboolean
lf_online_client_send(
	LfOnlineClient *self,
	LfOnlineOpcode  opcode,
	GVariant       *payload
);

/**
 * LfOnlineClient::state-changed:
 * @client: the #LfOnlineClient
 * @state: the new #LfOnlineState (as an integer)
 *
 * Emitted on every change of lf_online_client_get_state().
 */

/**
 * LfOnlineClient::notice:
 * @client: the #LfOnlineClient
 * @kind: the #LfOnlineNoticeKind (as an integer)
 * @text: the notice
 *
 * Emitted for every notice of the server (the message of the day too).
 */

/**
 * lf_online_client_get_presence:
 * @self: an #LfOnlineClient
 *
 * The chat log, the roster, friends and the chat commands of this
 * connection (U16.2).  It lives as long as the client and is emptied
 * when a new connection starts.
 *
 * Returns: (transfer none): the presence
 */
LfOnlinePresence *
lf_online_client_get_presence(LfOnlineClient *self);

/**
 * LfOnlineClient::message:
 * @client: the #LfOnlineClient
 * @opcode: the #LfOnlineOpcode (as an unsigned integer)
 * @payload: the validated payload
 *
 * Emitted, while online, for every server message the client itself does
 * not handle (the group messages of U16.3, %LF_ONLINE_OPCODE_PARTY_STATE
 * .. %LF_ONLINE_OPCODE_CREDIT); #LfOnlineParty listens to it.
 */

/* --- M16 (U16.5): server-side mods --- */

/**
 * LF_ONLINE_RULE_TIMEOUT_MS:
 * How long a formula waits for the server's value by default before
 * the game's own value stands (the option online.rule-timeout).
 */
#define LF_ONLINE_RULE_TIMEOUT_MS (250)

/**
 * LF_ONLINE_RULES_OWNER:
 * The owner tag of the formula handlers lf_online_client_bind_rules()
 * connects.
 */
#define LF_ONLINE_RULES_OWNER "online-rules"

/**
 * lf_online_client_set_local_mods:
 * @self: an #LfOnlineClient
 * @ids: (nullable) (array zero-terminated=1): the game's loaded client
 *   mods, %NULL to skip the check
 * @versions: (nullable) (array zero-terminated=1): their versions, in
 *   the same order
 *
 * The client mods the server's manifest is checked against: when the
 * server requires one that is missing or older, the client refuses the
 * server itself (%LF_ONLINE_STATE_REFUSED, %LF_ONLINE_REFUSAL_CLIENT_MODS,
 * the message lists them) before it is online.
 */
void
lf_online_client_set_local_mods(
	LfOnlineClient     *self,
	const gchar *const *ids,
	const gchar *const *versions
);

/**
 * lf_online_client_get_manifest:
 * @self: an #LfOnlineClient
 *
 * Returns: (transfer none) (nullable): the server's last mods message
 *   ("(a(sssas)asa(ss))"), kept after a refusal until the next connect
 */
GVariant *
lf_online_client_get_manifest(LfOnlineClient *self);

/**
 * lf_online_client_list_server_mods:
 * @self: an #LfOnlineClient
 *
 * Returns: (transfer full): the ids of the server's mods
 */
gchar **
lf_online_client_list_server_mods(LfOnlineClient *self);

/**
 * lf_online_client_list_rules:
 * @self: an #LfOnlineClient
 *
 * Returns: (transfer full): the formula hook nicks the server decides
 */
gchar **
lf_online_client_list_rules(LfOnlineClient *self);

/**
 * lf_online_client_list_commands:
 * @self: an #LfOnlineClient
 *
 * Returns: (transfer full): the server's player commands
 */
gchar **
lf_online_client_list_commands(LfOnlineClient *self);

/**
 * lf_online_client_send_command:
 * @self: an #LfOnlineClient
 * @line: the command line, with or without its slash ("roll 2d6")
 *
 * Sends a slash command to the server's mods; the answer arrives as
 * #LfOnlineClient::command-result with the returned id.
 *
 * Returns: the request id, 0 when not online
 */
guint64
lf_online_client_send_command(
	LfOnlineClient *self,
	const gchar    *line
);

/**
 * lf_online_client_set_rule_timeout:
 * @self: an #LfOnlineClient
 * @timeout_ms: how long a rule waits for the server (1 .. 10000 ms), or
 *   0 never to wait (the gaps unit): the bound rules then ask in the
 *   background and an answer serves the next report of the same fields
 *
 * Whatever the timeout, an answer is kept ten seconds for the same
 * fields (no second question), and nothing is asked while the session
 * defers to a realm-run room (the realm decides that room's outcomes).
 */
void
lf_online_client_set_rule_timeout(
	LfOnlineClient *self,
	guint           timeout_ms
);

/**
 * lf_online_client_get_rule_timeouts:
 * @self: an #LfOnlineClient
 *
 * Returns: rules whose answer did not come in time
 */
guint64
lf_online_client_get_rule_timeouts(LfOnlineClient *self);

/**
 * lf_online_client_evaluate_rule:
 * @self: an #LfOnlineClient
 * @hook: a rule's formula hook nick
 * @fields: (transfer floating): the formula's scalar fields (a{sv}),
 *   "value" among them
 * @value: (out) (transfer full): the server's value
 * @error: return location for a #GError
 *
 * Asks the server for a rule's value and waits for it, reading only
 * this connection, at most the rule timeout.
 *
 * Returns: %FALSE when not online, the server does not decide @hook
 *   (%LF_ERROR_NOT_FOUND) or no answer came in time (%LF_ERROR_IO)
 */
gboolean
lf_online_client_evaluate_rule(
	LfOnlineClient  *self,
	const gchar     *hook,
	GVariant        *fields,
	GVariant       **value,
	GError         **error
);

/**
 * lf_online_client_bind_rules:
 * @self: an #LfOnlineClient
 * @bus: the game's hook bus (where the formulas report)
 *
 * Connects a last handler (owner %LF_ONLINE_RULES_OWNER) to every rule
 * of the server's manifest: each report of that formula asks the server
 * (lf_online_client_evaluate_rule()) and takes its value.  The question
 * carries the event's scalar fields and, since the gaps unit, the facts
 * of the entities and items it holds as structured a{sv} fields (name,
 * kind, level, health, max-health; name, value, group, tier).  The online
 * feature binds when it is online; the handlers go with the connection.
 *
 * Returns: the rules bound
 */
guint
lf_online_client_bind_rules(
	LfOnlineClient *self,
	LfHookBus      *bus
);

/**
 * lf_online_client_unbind_rules:
 * @self: an #LfOnlineClient
 *
 * Disconnects the rule handlers.
 */
void
lf_online_client_unbind_rules(LfOnlineClient *self);

/**
 * LfOnlineClient::command-result:
 * @client: the #LfOnlineClient
 * @request: the id lf_online_client_send_command() returned
 * @ok: whether the command succeeded
 * @text: its answer or error
 *
 * Emitted when the server answered a slash command.
 */

G_END_DECLS

#endif /* LF_ONLINE_CLIENT_H */
