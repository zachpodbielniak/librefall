/*
 * lf-online-protocol.h - librefall's online wire protocol: opcodes,
 * message layouts, validation and the version notice
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M16 unit U16.1.  Every message is one libregnum LRGM frame
 * (lrg_mmo_protocol_encode(): big-endian header with the opcode and a
 * sequence) carried as the payload of an LrgNetMessage over the TLS
 * stream.  The frame's payload is a GVariant in normal form whose type is
 * fixed by the opcode.  Decoding checks the frame, the opcode, the
 * direction, the exact type, normal form, the per-opcode size limit and
 * every string and number in it, so the server never acts on a message
 * it has not fully validated.  See docs/online/protocol.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_ONLINE_PROTOCOL_H
#define LF_ONLINE_PROTOCOL_H

#include <glib-object.h>

#include "lf-types.h"

G_BEGIN_DECLS

/**
 * LF_ONLINE_PROTOCOL_VERSION:
 * The wire protocol version.  A client and a server talk only when their
 * protocol versions are equal and their librefall versions share the
 * major and minor number (lf_online_versions_compatible()).  Raised when
 * a message layout changes.
 */
#define LF_ONLINE_PROTOCOL_VERSION (1)

/**
 * LF_ONLINE_DEFAULT_PORT:
 * The TCP port a server listens on when its configuration names none.
 */
#define LF_ONLINE_DEFAULT_PORT (7710)

/**
 * LF_ONLINE_MAX_ACCOUNT:
 * The longest account id in bytes (ASCII letters, digits, '_' and '-').
 */
#define LF_ONLINE_MAX_ACCOUNT (64)

/**
 * LF_ONLINE_MAX_SECRET:
 * The longest password or token in bytes.
 */
#define LF_ONLINE_MAX_SECRET (1024)

/**
 * LF_ONLINE_MAX_DISPLAY_NAME:
 * The longest display name in bytes.
 */
#define LF_ONLINE_MAX_DISPLAY_NAME (32)

/**
 * LF_ONLINE_MAX_ROOM_KEY:
 * The longest room key in bytes (lf_online_room_key_parse()).
 */
#define LF_ONLINE_MAX_ROOM_KEY (128)

/**
 * LF_ONLINE_MAX_TEXT:
 * The longest free text (message of the day, notices, refusals) in bytes.
 */
#define LF_ONLINE_MAX_TEXT (2048)

/**
 * LfOnlineOpcode:
 * @LF_ONLINE_OPCODE_HELLO: client: the first message, "(usyssss)":
 *   protocol, librefall version, #LfOnlineMode, account, secret (password
 *   or token), wanted display name, profile name (nick "hello")
 * @LF_ONLINE_OPCODE_INPUT: client: a movement input, "(tdddd)": input
 *   sequence, displacement x, y, z, yaw (nick "input")
 * @LF_ONLINE_OPCODE_ENTER: client: the player entered a space, "(tsdddd)":
 *   the input sequence the arrival takes (inputs and arrivals share one
 *   sequence, so prediction restarts cleanly), room key, position x, y,
 *   z, yaw (nick "enter")
 * @LF_ONLINE_OPCODE_ACK: client: a state delta was applied, "(t)": its
 *   sequence (nick "ack")
 * @LF_ONLINE_OPCODE_PING: client: a latency probe, "(x)": client time in
 *   microseconds (nick "ping")
 * @LF_ONLINE_OPCODE_BYE: client: an orderly logout, "()" (nick "bye")
 * @LF_ONLINE_OPCODE_WELCOME: server: the login succeeded,
 *   "(ussssssxbtu)": protocol, server version, realm name, message of the
 *   day, account, display name, session token, token expiry (Unix
 *   seconds), guest, the player's entity id, ticks per second
 *   (nick "welcome")
 * @LF_ONLINE_OPCODE_REFUSE: server: the request is refused, "(ussu)":
 *   #LfOnlineRefusal, message, server version, protocol; the server closes
 *   the connection after it (nick "refuse")
 * @LF_ONLINE_OPCODE_STATE: server: one tick of state, "(tdddsm(ta(ttddday)at))":
 *   the last input applied, the authoritative position x, y, z, the room
 *   key, and maybe a replication page (sequence, updates (entity id,
 *   revision, x, y, z, state bytes), removed ids) (nick "state")
 * @LF_ONLINE_OPCODE_PONG: server: the answer to a ping, "(xx)": the
 *   client time echoed, server Unix time in microseconds (nick "pong")
 * @LF_ONLINE_OPCODE_NOTICE: server: a notice, "(us)": #LfOnlineNoticeKind,
 *   text (nick "notice")
 * @LF_ONLINE_OPCODE_PARTY: client (U16.3): a group command, "(yssu)":
 *   #LfPartyCommand, target (account or display name), text argument,
 *   number argument (nick "party")
 * @LF_ONLINE_OPCODE_VITALS: client (U16.3): the player's health, maximum,
 *   magicka, maximum, fatigue, maximum and level, "(uuuuuuu)" (nick
 *   "vitals")
 * @LF_ONLINE_OPCODE_KILL: client (U16.3): the player killed a foe,
 *   "(is)": Daggerfall's mobile id (-1 for none), name (nick "kill")
 * @LF_ONLINE_OPCODE_LOOT: client (U16.3): a body's items for the group's
 *   loot rule, "(sa(syuay))": source name; items (name, #LfItemTier,
 *   value, lf_item_save_state() in normal form) (nick "loot")
 * @LF_ONLINE_OPCODE_PARTY_STATE: server (U16.3): the player's group,
 *   "(tyssyyua(ssybyuuuuuuusddd))": group id (0: none), #LfPartyKind,
 *   leader account, master looter account, #LfPartyLootRule, roll
 *   threshold #LfItemTier, ready check id (0: none); members (account,
 *   display name, subgroup, online, #LfPartyReady, health, maximum,
 *   magicka, maximum, fatigue, maximum, level, room key, x, y, z)
 *   (nick "party-state")
 * @LF_ONLINE_OPCODE_PARTY_EVENT: server (U16.3): something happened to
 *   the group, "(ysssu)": #LfPartyEventKind, account, display name, text,
 *   number (nick "party-event")
 * @LF_ONLINE_OPCODE_LOOT_ROLL: server (U16.3): an item is rolled for or
 *   waits for the master looter, "(ussyuyu)": roll id, item name,
 *   looter's display name, #LfItemTier, value, mode (0 roll, 1 assign),
 *   seconds to answer (nick "loot-roll")
 * @LF_ONLINE_OPCODE_LOOT_AWARD: server (U16.3): who got an item,
 *   "(usssyuay)": roll id (0: no roll), item name, winner account, winner
 *   display name, #LfPartyRollChoice, roll (0 without), the item's state
 *   (to the winner only; empty for the others) (nick "loot-award")
 * @LF_ONLINE_OPCODE_CREDIT: server (U16.3): a group member near the
 *   player killed a foe, "(ssis)": account, display name, mobile id, name
 *   (nick "credit")
 * @LF_ONLINE_OPCODE_WORLD_ACTION: client (U17.1): a request to the shared
 *   world, "(ytsu)" (lf-online-world.h) (nick "world-action")
 * @LF_ONLINE_OPCODE_IMPORT: client (U17.1): the offline character to
 *   import once (nick "import")
 * @LF_ONLINE_OPCODE_MAIL: client (U17.1): a letter, "(sssuat)" (nick
 *   "mail")
 * @LF_ONLINE_OPCODE_CLOCK: server (U17.1): the realm clock, "(txd)"
 *   (nick "clock")
 * @LF_ONLINE_OPCODE_WORLD_EVENT: server (U17.1): something happened in
 *   the shared world, "(ytssi)" (nick "world-event")
 * @LF_ONLINE_OPCODE_CONTENTS: server (U17.1): a container's contents
 *   (nick "contents")
 * @LF_ONLINE_OPCODE_GRANT: server (U17.1): an item or gold with its
 *   receipt (nick "grant")
 * @LF_ONLINE_OPCODE_RECEIPT: server (U17.1): a signed receipt (nick
 *   "receipt")
 * @LF_ONLINE_OPCODE_CHARACTER: server (U17.1): the realm character
 *   (nick "character")
 * @LF_ONLINE_OPCODE_CARD: server (U17.1): an inspect card (nick "card")
 * @LF_ONLINE_OPCODE_MAILBOX: server (U17.1): the delivered letters (nick
 *   "mailbox")
 * @LF_ONLINE_OPCODE_CLOUD: client (U17.1): a cloud save request,
 *   "(ysuuay)": #LfWorldCloudOp, slot, chunk index, chunk count, the
 *   chunk of the compressed save (put only) (nick "cloud")
 * @LF_ONLINE_OPCODE_CLOUD_LIST: server (U17.1): the account's cloud
 *   saves, "(a(sxsuu))" (nick "cloud-list")
 * @LF_ONLINE_OPCODE_CLOUD_SAVE: server (U17.1): one chunk of a cloud
 *   save, "(sxuuay)": slot, stored (Unix s), chunk index, chunk count,
 *   the chunk of the compressed save converted to the server's save
 *   format (nick "cloud-save")
 * @LF_ONLINE_OPCODE_WEATHER: server (U17.1): the realm day's climate
 *   weathers, "(xay)": the day, six #LfWeatherType values (nick
 *   "weather")
 * @LF_ONLINE_OPCODE_JOURNEY: server (U17.1): the journey the realm
 *   decided, "(ttsuub)": the target asked for, the arrival target, the
 *   destination's name, game minutes, gold charged, interrupted (nick
 *   "journey")
 * @LF_ONLINE_OPCODE_FINDER: client (U19.1): a group finder request,
 *   "(yyiiuus)": #LfFinderCommand, #LfFinderKind, map x, map y, delve
 *   tier, role mask, text (lf-online-finder.h) (nick "finder")
 * @LF_ONLINE_OPCODE_FINDER_STATE: server (U19.1): the player's queue,
 *   proposal or instance (lf-online-finder.h) (nick "finder-state")
 * @LF_ONLINE_OPCODE_FINDER_EVENT: server (U19.1): something happened in
 *   the group finder, "(ysssu)": #LfFinderEventKind, who, activity,
 *   text, number (nick "finder-event")
 *
 * The operation of a message.  Values 1 .. 63 travel from the client to
 * the server, 64 .. 127 from the server to the client; values are
 * append-only (later units add theirs at the end of each range).  The
 * shared world of M17 (U17.1) starts at 32 and 96 so that it never
 * meets the values M16's parallel units take below them.
 */
typedef enum {
	LF_ONLINE_OPCODE_HELLO = 1,
	LF_ONLINE_OPCODE_INPUT = 2,
	LF_ONLINE_OPCODE_ENTER = 3,
	LF_ONLINE_OPCODE_ACK = 4,
	LF_ONLINE_OPCODE_PING = 5,
	LF_ONLINE_OPCODE_BYE = 6,
	/* U16.3 parties and raid groups */
	LF_ONLINE_OPCODE_PARTY = 7,
	LF_ONLINE_OPCODE_VITALS = 8,
	LF_ONLINE_OPCODE_KILL = 9,
	LF_ONLINE_OPCODE_LOOT = 10,
	/* U17.1 the shared world (the integration renumbers appended values) */
	LF_ONLINE_OPCODE_WORLD_ACTION = 32,
	LF_ONLINE_OPCODE_IMPORT = 33,
	LF_ONLINE_OPCODE_MAIL = 34,
	LF_ONLINE_OPCODE_CLOUD = 35,
	/* U19.1 the group finder (from 48, above every M17 and M18 unit's) */
	LF_ONLINE_OPCODE_FINDER = 48,
	LF_ONLINE_OPCODE_WELCOME = 64,
	LF_ONLINE_OPCODE_REFUSE = 65,
	LF_ONLINE_OPCODE_STATE = 66,
	LF_ONLINE_OPCODE_PONG = 67,
	LF_ONLINE_OPCODE_NOTICE = 68,
	/* U16.3 parties and raid groups */
	LF_ONLINE_OPCODE_PARTY_STATE = 69,
	LF_ONLINE_OPCODE_PARTY_EVENT = 70,
	LF_ONLINE_OPCODE_LOOT_ROLL = 71,
	LF_ONLINE_OPCODE_LOOT_AWARD = 72,
	LF_ONLINE_OPCODE_CREDIT = 73,
	/* U17.1 the shared world */
	LF_ONLINE_OPCODE_CLOCK = 96,
	LF_ONLINE_OPCODE_WORLD_EVENT = 97,
	LF_ONLINE_OPCODE_CONTENTS = 98,
	LF_ONLINE_OPCODE_GRANT = 99,
	LF_ONLINE_OPCODE_RECEIPT = 100,
	LF_ONLINE_OPCODE_CHARACTER = 101,
	LF_ONLINE_OPCODE_CARD = 102,
	LF_ONLINE_OPCODE_MAILBOX = 103,
	LF_ONLINE_OPCODE_CLOUD_LIST = 104,
	LF_ONLINE_OPCODE_CLOUD_SAVE = 105,
	LF_ONLINE_OPCODE_WEATHER = 106,
	LF_ONLINE_OPCODE_JOURNEY = 107,
	/* U19.1 the group finder (from 112) */
	LF_ONLINE_OPCODE_FINDER_STATE = 112,
	LF_ONLINE_OPCODE_FINDER_EVENT = 113
} LfOnlineOpcode;

GType lf_online_opcode_get_type(void) G_GNUC_CONST;
#define LF_TYPE_ONLINE_OPCODE (lf_online_opcode_get_type())

/**
 * LfOnlineMode:
 * @LF_ONLINE_MODE_LOGIN: log in with an account and its password
 *   (nick "login")
 * @LF_ONLINE_MODE_REGISTER: create the account, then log in
 *   (nick "register")
 * @LF_ONLINE_MODE_GUEST: play as a guest without an account; the guest's
 *   token resumes it until it expires (nick "guest")
 * @LF_ONLINE_MODE_RESUME: log in again with a session token from an
 *   earlier welcome (nick "resume")
 *
 * How a hello authenticates.
 */
typedef enum {
	LF_ONLINE_MODE_LOGIN,
	LF_ONLINE_MODE_REGISTER,
	LF_ONLINE_MODE_GUEST,
	LF_ONLINE_MODE_RESUME
} LfOnlineMode;

GType lf_online_mode_get_type(void) G_GNUC_CONST;
#define LF_TYPE_ONLINE_MODE (lf_online_mode_get_type())

/**
 * LfOnlineRefusal:
 * @LF_ONLINE_REFUSAL_VERSION: the client and server versions are not
 *   compatible (nick "version")
 * @LF_ONLINE_REFUSAL_BAD_CREDENTIALS: unknown account or wrong password
 *   (nick "bad-credentials")
 * @LF_ONLINE_REFUSAL_ACCOUNT_EXISTS: registering an account that exists
 *   (nick "account-exists")
 * @LF_ONLINE_REFUSAL_REGISTRATION_CLOSED: the server does not create
 *   accounts (nick "registration-closed")
 * @LF_ONLINE_REFUSAL_GUESTS_CLOSED: the server does not take guests
 *   (nick "guests-closed")
 * @LF_ONLINE_REFUSAL_BANNED: the account is banned (nick "banned")
 * @LF_ONLINE_REFUSAL_FULL: the realm is full (nick "full")
 * @LF_ONLINE_REFUSAL_ALREADY_ONLINE: the account is logged in already
 *   (nick "already-online")
 * @LF_ONLINE_REFUSAL_RATE_LIMITED: too many attempts or messages
 *   (nick "rate-limited")
 * @LF_ONLINE_REFUSAL_PROTOCOL: a malformed or unexpected message
 *   (nick "protocol")
 * @LF_ONLINE_REFUSAL_TIMEOUT: no hello in time, or idle too long
 *   (nick "timeout")
 * @LF_ONLINE_REFUSAL_TOKEN_EXPIRED: the session token is invalid or
 *   expired (nick "token-expired")
 * @LF_ONLINE_REFUSAL_SERVER_ERROR: the server failed (nick "server-error")
 * @LF_ONLINE_REFUSAL_KICKED: an administrator removed the player
 *   (nick "kicked")
 * @LF_ONLINE_REFUSAL_SHUTDOWN: the server is stopping (nick "shutdown")
 * @LF_ONLINE_REFUSAL_INVALID_NAME: the account id or display name is not
 *   allowed (nick "invalid-name")
 *
 * Why the server refuses a request and closes the connection.
 */
typedef enum {
	LF_ONLINE_REFUSAL_VERSION,
	LF_ONLINE_REFUSAL_BAD_CREDENTIALS,
	LF_ONLINE_REFUSAL_ACCOUNT_EXISTS,
	LF_ONLINE_REFUSAL_REGISTRATION_CLOSED,
	LF_ONLINE_REFUSAL_GUESTS_CLOSED,
	LF_ONLINE_REFUSAL_BANNED,
	LF_ONLINE_REFUSAL_FULL,
	LF_ONLINE_REFUSAL_ALREADY_ONLINE,
	LF_ONLINE_REFUSAL_RATE_LIMITED,
	LF_ONLINE_REFUSAL_PROTOCOL,
	LF_ONLINE_REFUSAL_TIMEOUT,
	LF_ONLINE_REFUSAL_TOKEN_EXPIRED,
	LF_ONLINE_REFUSAL_SERVER_ERROR,
	LF_ONLINE_REFUSAL_KICKED,
	LF_ONLINE_REFUSAL_SHUTDOWN,
	LF_ONLINE_REFUSAL_INVALID_NAME
} LfOnlineRefusal;

GType lf_online_refusal_get_type(void) G_GNUC_CONST;
#define LF_TYPE_ONLINE_REFUSAL (lf_online_refusal_get_type())

/**
 * LF_ONLINE_ERROR:
 *
 * The error domain of refused online requests; the codes are
 * #LfOnlineRefusal values, so a refusal travels from the server's
 * account service through the wire to the client's #GError unchanged.
 */
#define LF_ONLINE_ERROR (lf_online_refusal_quark())

/**
 * lf_online_refusal_quark:
 *
 * Returns: the #LF_ONLINE_ERROR domain
 */
GQuark
lf_online_refusal_quark(void);

/**
 * LfOnlineNoticeKind:
 * @LF_ONLINE_NOTICE_INFO: an information line (nick "info")
 * @LF_ONLINE_NOTICE_MOTD: the message of the day (nick "motd")
 * @LF_ONLINE_NOTICE_WARNING: a warning, e.g. a correction or a dropped
 *   message (nick "warning")
 * @LF_ONLINE_NOTICE_SHUTDOWN: the server will stop soon (nick "shutdown")
 *
 * What a server notice is.
 */
typedef enum {
	LF_ONLINE_NOTICE_INFO,
	LF_ONLINE_NOTICE_MOTD,
	LF_ONLINE_NOTICE_WARNING,
	LF_ONLINE_NOTICE_SHUTDOWN
} LfOnlineNoticeKind;

GType lf_online_notice_kind_get_type(void) G_GNUC_CONST;
#define LF_TYPE_ONLINE_NOTICE_KIND (lf_online_notice_kind_get_type())

/**
 * LF_ONLINE_PLAYER_FLAG_BOT:
 * The flag of a player body (%LF_ONLINE_ENTITY_PLAYER) that is one of the
 * realm's bots (M17 U17.3): a client may mark its name.
 */
#define LF_ONLINE_PLAYER_FLAG_BOT (1u << 0)

/**
 * LfOnlineEntityKind:
 * @LF_ONLINE_ENTITY_PLAYER: a player's body (nick "player")
 * @LF_ONLINE_ENTITY_FOE: a foe (nick "foe")
 * @LF_ONLINE_ENTITY_DOOR: a door or another moving object (nick "door")
 * @LF_ONLINE_ENTITY_LOOT: a loot pile or container (nick "loot")
 * @LF_ONLINE_ENTITY_OBJECT: anything else a room publishes (nick "object")
 *
 * What a replicated entity is: the first field of its public state
 * (lf_online_entity_state_new()).
 */
typedef enum {
	LF_ONLINE_ENTITY_PLAYER,
	LF_ONLINE_ENTITY_FOE,
	LF_ONLINE_ENTITY_DOOR,
	LF_ONLINE_ENTITY_LOOT,
	LF_ONLINE_ENTITY_OBJECT
} LfOnlineEntityKind;

GType lf_online_entity_kind_get_type(void) G_GNUC_CONST;
#define LF_TYPE_ONLINE_ENTITY_KIND (lf_online_entity_kind_get_type())

/**
 * LfOnlineSpaceKind:
 * @LF_ONLINE_SPACE_EXTERIOR: one map pixel of the overworld,
 *   "exterior:X,Y" (nick "exterior")
 * @LF_ONLINE_SPACE_DUNGEON: the dungeon of a map pixel, "dungeon:X,Y"
 *   (nick "dungeon")
 * @LF_ONLINE_SPACE_INTERIOR: a building interior,
 *   "interior:X,Y:BX,BY:R" or "interior:custom:NAME" (nick "interior")
 *
 * The kind of space a room stands for.
 */
typedef enum {
	LF_ONLINE_SPACE_EXTERIOR,
	LF_ONLINE_SPACE_DUNGEON,
	LF_ONLINE_SPACE_INTERIOR
} LfOnlineSpaceKind;

GType lf_online_space_kind_get_type(void) G_GNUC_CONST;
#define LF_TYPE_ONLINE_SPACE_KIND (lf_online_space_kind_get_type())

/**
 * lf_online_opcode_get_signature:
 * @opcode: an #LfOnlineOpcode value
 *
 * Returns: (transfer none) (nullable): the GVariant type string of the
 *   opcode's payload, %NULL for an unknown opcode
 */
const gchar *
lf_online_opcode_get_signature(guint opcode);

/**
 * lf_online_opcode_get_limit:
 * @opcode: an #LfOnlineOpcode value
 *
 * Returns: the largest payload in bytes the opcode may carry, 0 for an
 *   unknown opcode
 */
gsize
lf_online_opcode_get_limit(guint opcode);

/**
 * lf_online_opcode_is_from_client:
 * @opcode: an #LfOnlineOpcode value
 *
 * Returns: %TRUE when the opcode is a known client-to-server opcode
 */
gboolean
lf_online_opcode_is_from_client(guint opcode);

/**
 * lf_online_encode:
 * @opcode: an #LfOnlineOpcode
 * @sequence: nonzero message sequence, strictly increasing per sender
 * @payload: (transfer floating): the payload of the opcode's type
 * @error: return location for a #GError
 *
 * Validates @payload exactly as lf_online_decode() would and encodes it
 * as one LRGM frame.  Server-to-client state is compressed; nothing that
 * carries a secret ever is.
 *
 * Returns: (transfer full) (nullable): the frame, or %NULL with
 *   %LF_ERROR_INVALID_DATA
 */
GBytes *
lf_online_encode(
	LfOnlineOpcode   opcode,
	guint64          sequence,
	GVariant        *payload,
	GError         **error
);

/**
 * lf_online_decode:
 * @frame: an untrusted frame
 * @from_client: %TRUE on the server (only client opcodes are accepted),
 *   %FALSE on the client (only server opcodes)
 * @opcode: (out): the decoded opcode
 * @sequence: (out): the decoded sequence
 * @error: return location for a #GError
 *
 * Decodes and validates a frame: the LRGM header, a known opcode of the
 * right direction, the per-opcode size limit, the exact payload type in
 * normal form, the length of every string, finite numbers and the value
 * ranges of enums.
 *
 * Returns: (transfer full) (nullable): the payload, or %NULL with
 *   %LF_ERROR_INVALID_DATA
 */
GVariant *
lf_online_decode(
	GBytes   *frame,
	gboolean  from_client,
	guint    *opcode,
	guint64  *sequence,
	GError  **error
);

/**
 * lf_online_validate:
 * @opcode: an #LfOnlineOpcode
 * @payload: a payload of the opcode's type
 * @error: return location for a #GError
 *
 * The content checks of lf_online_decode() alone: string lengths and
 * encodings, finite numbers, enum ranges, room keys.
 *
 * Returns: %TRUE when @payload is acceptable
 */
gboolean
lf_online_validate(
	guint      opcode,
	GVariant  *payload,
	GError   **error
);

/**
 * lf_online_account_is_valid:
 * @account: (nullable): an account id
 *
 * Returns: %TRUE for 1 to %LF_ONLINE_MAX_ACCOUNT ASCII letters, digits,
 *   '_' or '-' (the rule of libregnum's #LrgMmoAuth)
 */
gboolean
lf_online_account_is_valid(const gchar *account);

/**
 * lf_online_display_name_is_valid:
 * @name: (nullable): a display name
 *
 * Returns: %TRUE for 3 to %LF_ONLINE_MAX_DISPLAY_NAME bytes of UTF-8
 *   letters, digits, spaces, '\'' and '-', starting with a letter, no
 *   double spaces and no space at either end
 */
gboolean
lf_online_display_name_is_valid(const gchar *name);

/**
 * lf_online_room_key_parse:
 * @key: (nullable): a room key
 * @kind: (out) (optional): the space kind
 * @map_x: (out) (optional): the map pixel X (0 for a custom interior)
 * @map_y: (out) (optional): the map pixel Y (0 for a custom interior)
 *
 * Parses a room key: "exterior:X,Y", "dungeon:X,Y",
 * "interior:X,Y:BX,BY:R" or "interior:custom:NAME", with the map pixel
 * inside Daggerfall's 1000 x 500 map, block numbers and the record below
 * 1024, and a custom name of 1 to 64 letters, digits, '_', '-' or '.'.
 * The server accepts no other room.
 *
 * Returns: %TRUE when @key is a valid room key
 */
gboolean
lf_online_room_key_parse(
	const gchar        *key,
	LfOnlineSpaceKind  *kind,
	gint               *map_x,
	gint               *map_y
);

/**
 * lf_online_room_key_for_world:
 * @world: the session's world
 *
 * The room of the space the player is in: the current map pixel outside
 * ("exterior:X,Y"), otherwise lf_world_get_space_key() (the dungeon of
 * the pixel, or the interior).
 *
 * Returns: (transfer full) (nullable): the room key, %NULL when the
 *   world has no space
 */
gchar *
lf_online_room_key_for_world(LfWorld *world);

/**
 * lf_online_parse_address:
 * @text: "HOST", "HOST:PORT", "[IPV6]" or "[IPV6]:PORT"
 * @host: (out) (transfer full): the host
 * @port: (out): the port (%LF_ONLINE_DEFAULT_PORT when absent)
 * @error: return location for a #GError
 *
 * Returns: %TRUE when @text names a host (letters, digits, '.', '-',
 *   ':' inside brackets) and a port of 1 to 65535
 */
gboolean
lf_online_parse_address(
	const gchar  *text,
	gchar       **host,
	guint        *port,
	GError      **error
);

/**
 * lf_online_versions_compatible:
 * @a: a librefall version "MAJOR.MINOR.MICRO"
 * @b: another version
 *
 * Releases that share the major and minor number play together: a minor
 * release changes rules, saves or the mod API, a micro release fixes.
 *
 * Returns: %TRUE when both parse and share major and minor
 */
gboolean
lf_online_versions_compatible(
	const gchar *a,
	const gchar *b
);

/**
 * lf_online_version_notice:
 * @client_version: the client's librefall version
 * @client_protocol: the client's protocol version
 * @server_version: the server's librefall version
 * @server_protocol: the server's protocol version
 *
 * The text shown when a client and a server do not match: which versions
 * they run and who has to update.
 *
 * Returns: (transfer full): the notice
 */
gchar *
lf_online_version_notice(
	const gchar *client_version,
	guint        client_protocol,
	const gchar *server_version,
	guint        server_protocol
);

/**
 * lf_online_entity_state_new:
 * @kind: what the entity is
 * @name: the name shown over it (may be empty)
 * @yaw: its heading in degrees
 * @flags: kind-specific bits (a door's open state, a loot pile's
 *   emptiness, a foe's hostility, ...)
 *
 * The public replicated state of an entity, "(ysdu)" in normal form.  It
 * never carries private account data.
 *
 * Returns: (transfer full): the state bytes
 */
GBytes *
lf_online_entity_state_new(
	LfOnlineEntityKind  kind,
	const gchar        *name,
	gdouble             yaw,
	guint32             flags
);

/**
 * lf_online_entity_state_parse:
 * @state: state bytes from a replication page
 * @kind: (out) (optional): the kind
 * @name: (out) (optional) (transfer full): the name
 * @yaw: (out) (optional): the heading
 * @flags: (out) (optional): the flags
 *
 * Returns: %TRUE when @state is a valid entity state
 */
gboolean
lf_online_entity_state_parse(
	GBytes              *state,
	LfOnlineEntityKind  *kind,
	gchar              **name,
	gdouble             *yaw,
	guint32             *flags
);

/* --- U19.1: instances (a room per group) --- */

/**
 * LF_ONLINE_MAX_INSTANCE_TAG:
 *
 * The longest instance tag of a dungeon room key.
 */
#define LF_ONLINE_MAX_INSTANCE_TAG (32)

/**
 * lf_online_room_key_get_instance:
 * @key: a room key
 *
 * The instance tag of a dungeon instance's room key
 * ("dungeon:<x>,<y>:<tag>": the group finder's instances and M12's
 * delves; the tag is letters, digits and '-').
 *
 * Returns: (transfer none) (nullable): the tag inside @key, %NULL for a
 *   room that is no instance or a bad key
 */
const gchar *
lf_online_room_key_get_instance(const gchar *key);

/**
 * lf_online_room_key_get_base:
 * @key: a room key
 *
 * Returns: (transfer full) (nullable): @key without its instance tag (the
 *   classic room the instance copies), a copy of @key for a room that is
 *   no instance, %NULL for a bad key
 */
gchar *
lf_online_room_key_get_base(const gchar *key);

/**
 * lf_online_instance_tag_is_valid:
 * @tag: (nullable): an instance tag
 *
 * Returns: whether @tag is 1 to %LF_ONLINE_MAX_INSTANCE_TAG letters,
 *   digits and '-'
 */
gboolean
lf_online_instance_tag_is_valid(const gchar *tag);

G_END_DECLS

#endif /* LF_ONLINE_PROTOCOL_H */
