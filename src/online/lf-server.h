/*
 * lf-server.h - the librefall realm server: transport, login, rooms and
 * replication
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M16 unit U16.1.  An #LfServer listens with libregnum's LrgNetServer
 * over TLS, admits players through #LfServerAccounts and LrgMmoRealm
 * (one seat per account, an idle deadline, a command token bucket),
 * puts each player in the room of the space they are in (a map pixel, a
 * dungeon or an interior: an LrgMmoRealm zone per room key) and runs the
 * rooms at the realm's fixed 50 ms tick: validated movement input moves
 * the player's authoritative body, and LrgMmoReplicator sends every
 * player the bodies and room objects (foes, doors, loot) near them as
 * bandwidth-bounded pages.  The client trusts the server for every
 * position it has not predicted itself.  See docs/online/architecture.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_SERVER_H
#define LF_SERVER_H

#include <gio/gio.h>

#include "lf-types.h"
#include "online/lf-online-protocol.h"
#include "online/lf-server-config.h"
#include "online/lf-server-store.h"
#include "online/lf-server-accounts.h"
#include "online/lf-online-social.h"
#include "online/lf-server-social.h"
#include "online/lf-server-groups.h"
#include "online/lf-server-world.h"

G_BEGIN_DECLS

/* ------------------------------------------------------------------ */
/* LfServerRoom                                                       */

#define LF_TYPE_SERVER_ROOM (lf_server_room_get_type())
G_DECLARE_FINAL_TYPE(LfServerRoom, lf_server_room, LF, SERVER_ROOM, GObject)

/**
 * lf_server_room_get_key:
 * @self: an #LfServerRoom
 *
 * Returns: (transfer none): the room key ("exterior:X,Y", ...)
 */
const gchar *
lf_server_room_get_key(LfServerRoom *self);

/**
 * lf_server_room_get_kind:
 * @self: an #LfServerRoom
 *
 * Returns: the kind of space
 */
LfOnlineSpaceKind
lf_server_room_get_kind(LfServerRoom *self);

/**
 * lf_server_room_get_player_count:
 * @self: an #LfServerRoom
 *
 * Returns: the players in the room
 */
guint
lf_server_room_get_player_count(LfServerRoom *self);

/**
 * lf_server_room_get_object_count:
 * @self: an #LfServerRoom
 *
 * Returns: the objects the room publishes
 */
guint
lf_server_room_get_object_count(LfServerRoom *self);

/**
 * lf_server_room_publish:
 * @self: an #LfServerRoom
 * @object_id: the object's id within the room (e.g. a scene load id)
 * @kind: what it is (not %LF_ONLINE_ENTITY_PLAYER)
 * @name: (nullable): the name shown over it
 * @x: position X in the room's frame
 * @y: position Y
 * @z: position Z
 * @yaw: heading in degrees
 * @flags: kind-specific state (a door's open bit, a pile's emptiness)
 * @error: return location for a #GError
 *
 * Publishes or updates an authoritative room object; every player near
 * it receives the change at the next tick.  This is how the server's
 * rooms share foes, doors and loot changes (M17 drives them from a
 * server-side session; mods may publish their own).
 *
 * Returns: the object's realm-wide entity id, or 0 with @error
 */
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
);

/**
 * lf_server_room_remove:
 * @self: an #LfServerRoom
 * @object_id: an object published with lf_server_room_publish()
 *
 * Removes the object; players near it receive the removal.
 *
 * Returns: %TRUE when the object existed
 */
gboolean
lf_server_room_remove(
	LfServerRoom *self,
	guint32       object_id
);

/* ------------------------------------------------------------------ */
/* LfServer                                                           */

#define LF_TYPE_SERVER (lf_server_get_type())
G_DECLARE_FINAL_TYPE(LfServer, lf_server, LF, SERVER, GObject)

/**
 * lf_server_new:
 * @config: the configuration (validated here; kept by reference and
 *   treated as read-only while the server runs)
 * @error: return location for a #GError
 *
 * Opens the store (converting the realm record when needed), starts the
 * account worker and loads the TLS certificate.  Nothing listens yet.
 *
 * Returns: (transfer full) (nullable): the server, or %NULL with
 *   %LF_ERROR_CONFIG or %LF_ERROR_IO
 */
LfServer *
lf_server_new(
	LfServerConfig  *config,
	GError         **error
);

/**
 * lf_server_start:
 * @self: an #LfServer
 * @error: return location for a #GError
 *
 * Listens and attaches the server's 5 ms poll source to the thread-default
 * main context: from now on the server runs while that context runs.
 *
 * Returns: %TRUE when listening
 */
gboolean
lf_server_start(
	LfServer  *self,
	GError   **error
);

/**
 * lf_server_stop:
 * @self: an #LfServer
 *
 * Tells every player the server is stopping, saves their profiles and
 * the realm, and closes every connection.  Idempotent.
 */
void
lf_server_stop(LfServer *self);

/**
 * lf_server_is_running:
 * @self: an #LfServer
 *
 * Returns: whether the server listens
 */
gboolean
lf_server_is_running(LfServer *self);

/**
 * lf_server_iterate:
 * @self: an #LfServer
 *
 * One pass of the server: reads every connection, runs the realm's due
 * fixed ticks (sending state), expires idle players and slow hellos,
 * closes refused connections.  The poll source calls it; tests may too.
 */
void
lf_server_iterate(LfServer *self);

/**
 * lf_server_get_port:
 * @self: an #LfServer
 *
 * Returns: the port it listens on (the real one when configured as 0)
 */
guint
lf_server_get_port(LfServer *self);

/**
 * lf_server_get_config:
 * @self: an #LfServer
 *
 * Returns: (transfer none): the configuration
 */
LfServerConfig *
lf_server_get_config(LfServer *self);

/**
 * lf_server_get_store:
 * @self: an #LfServer
 *
 * Returns: (transfer none): the persistent store
 */
LfServerStore *
lf_server_get_store(LfServer *self);

/**
 * lf_server_get_accounts:
 * @self: an #LfServer
 *
 * Returns: (transfer none): the account service
 */
LfServerAccounts *
lf_server_get_accounts(LfServer *self);

/**
 * lf_server_get_realm_name:
 * @self: an #LfServer
 *
 * Returns: (transfer none): the realm's name
 */
const gchar *
lf_server_get_realm_name(LfServer *self);

/**
 * lf_server_get_player_count:
 * @self: an #LfServer
 *
 * Returns: the logged-in players
 */
guint
lf_server_get_player_count(LfServer *self);

/**
 * lf_server_get_room_count:
 * @self: an #LfServer
 *
 * Returns: the open rooms
 */
guint
lf_server_get_room_count(LfServer *self);

/**
 * lf_server_get_room:
 * @self: an #LfServer
 * @key: a room key
 *
 * Returns: (transfer none) (nullable): the open room, %NULL when no one
 *   is there and it publishes nothing
 */
LfServerRoom *
lf_server_get_room(
	LfServer    *self,
	const gchar *key
);

/**
 * lf_server_open_room:
 * @self: an #LfServer
 * @key: a valid room key
 * @error: return location for a #GError
 *
 * Opens a room before anyone enters it (to publish its objects).
 *
 * Returns: (transfer none) (nullable): the room
 */
LfServerRoom *
lf_server_open_room(
	LfServer     *self,
	const gchar  *key,
	GError      **error
);

/**
 * lf_server_get_player_room:
 * @self: an #LfServer
 * @account: an account id
 *
 * Returns: (transfer none) (nullable): the room key the logged-in
 *   player is in
 */
const gchar *
lf_server_get_player_room(
	LfServer    *self,
	const gchar *account
);

/**
 * lf_server_get_player_position:
 * @self: an #LfServer
 * @account: an account id
 * @position: (out caller-allocates) (array fixed-size=3): the
 *   authoritative position
 *
 * Returns: %TRUE when the player is logged in and in a room
 */
gboolean
lf_server_get_player_position(
	LfServer    *self,
	const gchar *account,
	gdouble     *position
);

/**
 * lf_server_kick:
 * @self: an #LfServer
 * @account: an account id
 * @reason: (nullable): the message shown to the player
 *
 * Removes a logged-in player (%LF_ONLINE_REFUSAL_KICKED).
 *
 * Returns: %TRUE when the player was online
 */
gboolean
lf_server_kick(
	LfServer    *self,
	const gchar *account,
	const gchar *reason
);

/**
 * lf_server_get_dropped_messages:
 * @self: an #LfServer
 *
 * Returns: messages dropped by the rate limits since the start
 */
guint64
lf_server_get_dropped_messages(LfServer *self);

/**
 * lf_server_get_clamped_inputs:
 * @self: an #LfServer
 *
 * Returns: movement inputs shortened to max-speed since the start
 */
guint64
lf_server_get_clamped_inputs(LfServer *self);

/* --- U16.3: what the groups need of the server --- */

/**
 * lf_server_get_groups:
 * @self: an #LfServer
 *
 * Returns: (transfer none): the server's parties and raid groups
 */
LfServerGroups *
lf_server_get_groups(LfServer *self);

/**
 * lf_server_find_player:
 * @self: an #LfServer
 * @name: an account, or a display name (case does not matter)
 *
 * Returns: (nullable): the account of the playing player @name names
 */
const gchar *
lf_server_find_player(
	LfServer    *self,
	const gchar *name
);

/* --- U17.1: what the shared world needs of the server --- */

/**
 * lf_server_get_world:
 * @self: an #LfServer
 * Returns: (transfer none): the server's shared world (server-run rooms,
 *   the realm clock, realm characters, mail)
 */
LfServerWorld *
lf_server_get_world(LfServer *self);

/**
 * lf_server_teleport_player:
 * @self: an #LfServer
 * @account: a playing account in a room
 * @x: the new authoritative position X in the room's frame
 * @y: Y
 * @z: Z
 * Moves a player's body (a respawn); the client is corrected by the
 * next state message.
 * Returns: %FALSE when @account is not playing in a room
 */
gboolean
lf_server_teleport_player(
	LfServer    *self,
	const gchar *account,
	gdouble      x,
	gdouble      y,
	gdouble      z
);

/**
 * lf_server_list_room_players:
 * @self: an #LfServer
 * @key: a room key
 * Returns: (transfer full) (element-type utf8): the accounts playing in
 *   that room, sorted
 */
GPtrArray *
lf_server_list_room_players(
	LfServer    *self,
	const gchar *key
);

/* --- U17.3: bots, players without a connection --- */

/**
 * LF_SERVER_BOT_PREFIX:
 * Every bot's account starts with it; no player account may (the
 * account service refuses it like "guest-").
 */
#define LF_SERVER_BOT_PREFIX "bot-"

/**
 * lf_server_account_is_bot:
 * @account: (nullable): an account
 * Returns: whether @account is a bot's (%LF_SERVER_BOT_PREFIX)
 */
gboolean
lf_server_account_is_bot(const gchar *account);

/**
 * lf_server_add_bot:
 * @self: an #LfServer
 * @account: the bot's account (%LF_SERVER_BOT_PREFIX, then letters,
 *   digits, _ or -)
 * @display_name: the name others see
 * @key: the room it stands in
 * @x: position X in the room's frame
 * @y: Y
 * @z: Z
 * @yaw: heading in degrees
 * @error: return location for a #GError
 * Logs a bot in: a seat of the realm (a local session of
 * #LrgMmoRealm, never expired as idle) without a connection, a
 * replicated player body (flag %LF_ONLINE_PLAYER_FLAG_BOT) and a guest's
 * realm character (#LfServer::player-joined), so nothing of it is
 * stored.  Messages sent to it go to #LfServer::bot-message.
 * Returns: %TRUE when the bot plays; %FALSE with %LF_ERROR_INVALID_DATA
 *   (a bad name or place) or %LF_ERROR_NOT_ALLOWED (playing already, the
 *   realm or the place full)
 */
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
);

/**
 * lf_server_remove_bot:
 * @self: an #LfServer
 * @account: a bot's account
 * Logs the bot out (#LfServer::player-left).
 * Returns: %TRUE when it played
 */
gboolean
lf_server_remove_bot(
	LfServer    *self,
	const gchar *account
);

/**
 * lf_server_place_bot:
 * @self: an #LfServer
 * @account: a bot's account
 * @key: (nullable): the room, %NULL for the one it is in
 * @x: the new authoritative position X
 * @y: Y
 * @z: Z
 * @yaw: heading in degrees
 * @error: return location for a #GError
 * Moves a bot's body (the server moves its bots itself; nothing clamps
 * them but their motor), into another room when @key differs.
 * Returns: %TRUE when moved
 */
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
);

/**
 * lf_server_is_player_bot:
 * @self: an #LfServer
 * @account: an account
 * Returns: whether @account is a playing bot
 */
gboolean
lf_server_is_player_bot(
	LfServer    *self,
	const gchar *account
);

/**
 * lf_server_get_bot_count:
 * @self: an #LfServer
 * Returns: the bots playing (lf_server_get_player_count() counts the
 *   players only)
 */
guint
lf_server_get_bot_count(LfServer *self);

/**
 * lf_server_get_player_yaw:
 * @self: an #LfServer
 * @account: a playing account
 * @out_yaw: (out): its heading in degrees
 * Returns: %TRUE when @account plays in a room
 */
gboolean
lf_server_get_player_yaw(
	LfServer    *self,
	const gchar *account,
	gdouble     *out_yaw
);

/* --- what shots and spells between players need of the server (M17
 * U17.5; the same as M19 U19.2's) --- */

/**
 * lf_server_get_player_entity_id:
 * @self: an #LfServer
 * @account: a playing account (a bot's too)
 * Returns: the replicated entity id of its body, 0 when not playing
 */
guint64
lf_server_get_player_entity_id(
	LfServer    *self,
	const gchar *account
);

/**
 * lf_server_find_player_by_entity:
 * @self: an #LfServer
 * @entity: a replicated entity id
 * Returns: (nullable): the account whose body @entity is
 */
const gchar *
lf_server_find_player_by_entity(
	LfServer *self,
	guint64   entity
);

/**
 * LfServer::bot-message:
 * @server: the #LfServer
 * @account: the bot
 * @opcode: the message's #LfOnlineOpcode
 * @payload: its payload
 * A message the server sent to a bot (U17.3): whoever runs the bot
 * hears what a client would have received.
 */

/**
 * LfServer::player-joined:
 * @server: the #LfServer
 * @account: the verified account
 * @display_name: the name others see
 *
 * Emitted after a player's welcome was sent.
 */

/**
 * LfServer::player-left:
 * @server: the #LfServer
 * @account: the account
 *
 * Emitted after a player's connection closed and its profile was saved.
 */

/**
 * LfServer::room-opened:
 * @server: the #LfServer
 * @room: the new #LfServerRoom
 *
 * Emitted when a room opens (someone entered its space, or
 * lf_server_open_room()).
 */

/**
 * LfServer::room-closed:
 * @server: the #LfServer
 * @key: the room key
 *
 * Emitted when an empty room without objects closed.
 */

/* --- U16.2: presence (used by #LfServerSocial and later units) --- */

/**
 * lf_server_get_social:
 * @self: an #LfServer
 *
 * Returns: (transfer none): the realm's presence: chat, roster, friends,
 *   moderation
 */
LfServerSocial *
lf_server_get_social(LfServer *self);

/**
 * lf_server_send_to:
 * @self: an #LfServer
 * @account: a logged-in account
 * @opcode: a server opcode
 * @payload: (transfer floating): its payload (validated before sending)
 *
 * Queues one message for a player.
 *
 * Returns: %TRUE when queued; %FALSE for an account not online or a
 *   payload that does not validate
 */
gboolean
lf_server_send_to(
	LfServer       *self,
	const gchar    *account,
	LfOnlineOpcode  opcode,
	GVariant       *payload
);

/**
 * lf_server_notify:
 * @self: an #LfServer
 * @account: (nullable): a logged-in account, %NULL for every player
 * @kind: the notice's kind
 * @text: the line (made valid UTF-8 and cut to the wire's limit)
 *
 * Sends a notice to one player or to all (presence, server mods, the
 * console).
 *
 * Returns: how many players it reached (0: @account is not online)
 */
guint
lf_server_notify(
	LfServer           *self,
	const gchar        *account,
	LfOnlineNoticeKind  kind,
	const gchar        *text
);

/**
 * lf_server_announce:
 * @self: an #LfServer
 * @kind: the notice's kind
 * @text: the line
 *
 * Sends a notice to every logged-in player.
 *
 * Returns: how many players it went to
 */
guint
lf_server_announce(
	LfServer           *self,
	LfOnlineNoticeKind  kind,
	const gchar        *text
);

/**
 * lf_server_list_players:
 * @self: an #LfServer
 *
 * Returns: (transfer full) (array zero-terminated=1): the logged-in
 *   accounts, sorted
 */
gchar **
lf_server_list_players(LfServer *self);

/**
 * lf_server_get_name_owner:
 * @self: an #LfServer
 * @name: a display name (case does not matter)
 *
 * The gaps unit: the realm's index of display names, kept since state
 * format 10: each registered account holds the name it last played as;
 * nobody else may log in as it (a numeric suffix is added instead).
 *
 * Returns: (nullable): the account holding @name, online or not
 */
const gchar *
lf_server_get_name_owner(
	LfServer    *self,
	const gchar *name
);

/**
 * lf_server_get_player_display_name:
 * @self: an #LfServer
 * @account: an account
 *
 * Returns: (nullable): its display name while it plays
 */
const gchar *
lf_server_get_player_display_name(
	LfServer    *self,
	const gchar *account
);

/**
 * lf_server_get_player_entity:
 * @self: an #LfServer
 * @account: an account
 *
 * Returns: the replicated body's entity id while it plays, 0 otherwise
 */
guint64
lf_server_get_player_entity(
	LfServer    *self,
	const gchar *account
);

/**
 * lf_server_is_player_guest:
 * @self: an #LfServer
 * @account: an account
 *
 * Returns: %TRUE for a guest playing now
 */
gboolean
lf_server_is_player_guest(
	LfServer    *self,
	const gchar *account
);

/**
 * lf_server_get_player_role:
 * @self: an #LfServer
 * @account: an account
 *
 * Returns: the role of a player online (from its profile), player
 *   otherwise
 */
LfOnlineRole
lf_server_get_player_role(
	LfServer    *self,
	const gchar *account
);

/**
 * lf_server_set_player_role:
 * @self: an #LfServer
 * @account: an account playing now (not a guest)
 * @role: the new role
 *
 * Changes the role and writes the profile at once.
 *
 * Returns: %TRUE when changed
 */
gboolean
lf_server_set_player_role(
	LfServer     *self,
	const gchar  *account,
	LfOnlineRole  role
);

/**
 * lf_server_set_player_flags:
 * @self: an #LfServer
 * @account: an account playing now
 * @flags: the body's flags (lf_online_player_flags_pack())
 *
 * Republishes the player's body with @flags when they changed.
 *
 * Returns: %TRUE when the player is online
 */
gboolean
lf_server_set_player_flags(
	LfServer    *self,
	const gchar *account,
	guint32      flags
);

G_END_DECLS

#endif /* LF_SERVER_H */
