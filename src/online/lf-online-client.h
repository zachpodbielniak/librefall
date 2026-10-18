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

G_END_DECLS

#endif /* LF_ONLINE_CLIENT_H */
