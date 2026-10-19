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
 * LF_ONLINE_DATAGRAM_IDENTITY:
 * The name in the server's DTLS certificate (the gaps unit): the client
 * checks the datagram channel's server against it and the certificate
 * the offer carried, never against a public authority.
 */
#define LF_ONLINE_DATAGRAM_IDENTITY "librefall-realm"

/**
 * LF_ONLINE_DATAGRAM_MAX:
 * The largest message the datagram channel carries (libregnum's
 * %LrgMmoDatagram payload limit); a larger room state goes over the TLS
 * stream.
 */
#define LF_ONLINE_DATAGRAM_MAX (1100)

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
 * LF_ONLINE_MAX_LOOKS:
 *
 * The most entries of a looks message (one per equipped slot), each
 * string at most %LF_ONLINE_MAX_LOOK bytes (M21 integration).
 */
#define LF_ONLINE_MAX_LOOKS (32)

/**
 * LF_ONLINE_CHAT_MAX_LINKS:
 *
 * The gaps unit (G4): the most item links one chat line carries.  A
 * link is written "[item:N]" in the line's text, N from 1.
 */
#define LF_ONLINE_CHAT_MAX_LINKS (3)

/**
 * LF_ONLINE_MAX_LOOK:
 *
 * The longest slot nick or appearance id of a looks message.
 */
#define LF_ONLINE_MAX_LOOK (128)

/**
 * LF_ONLINE_MAX_COMMAND:
 * The longest slash command line a client sends, in bytes (M16 U16.5).
 */
#define LF_ONLINE_MAX_COMMAND (512)

/**
 * LF_ONLINE_MAX_MOD_ID:
 * The longest mod id in a server's mod manifest, in bytes (M16 U16.5).
 */
#define LF_ONLINE_MAX_MOD_ID (64)

/**
 * LF_ONLINE_MAX_COINS:
 * The largest amount of gold any market or trade message names (M18).
 */
#define LF_ONLINE_MAX_COINS (G_GINT64_CONSTANT(1000000000000))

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
 * @LF_ONLINE_OPCODE_TRADE: client (M18): a trade action, "(usxa{sv})":
 *   #LfTradeAction, the partner's account (or ""), a number (gold, an
 *   item index), an item state (empty unless offering an item)
 *   (nick "trade")
 * @LF_ONLINE_OPCODE_MARKET: client (M18): a market request, "(tua{sv})":
 *   the client's request id (nonzero), #LfMarketAction, its arguments
 *   (nick "market")
 * @LF_ONLINE_OPCODE_ESTATE: client (M18 U18.3): an estate request,
 *   "(tua{sv})": the request id (nonzero), the #LfOnlineEstateAction and
 *   its arguments (docs/online/estate.org) (nick "estate")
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
 * @LF_ONLINE_OPCODE_APPEARANCE: client (U16.2): how the player's body
 *   looks, "(yyy)": #LfRace, #LfMobileGender, outfit 0 .. 3 (nick
 *   "appearance")
 * @LF_ONLINE_OPCODE_CHAT: client (U16.2): a chat line, "(yss)":
 *   #LfOnlineChatChannel, target (whisper: a display name; custom: the
 *   channel), text (nick "chat")
 * @LF_ONLINE_OPCODE_EMOTE: client (U16.2): an emote, "(ys)":
 *   #LfOnlineEmote, target display name or "" (nick "emote")
 * @LF_ONLINE_OPCODE_ROLL: client (U16.2): roll dice, "(uu)": the lowest
 *   and the highest result (nick "roll")
 * @LF_ONLINE_OPCODE_SOCIAL: client (U16.2): friends, ignores, channels,
 *   reports and the roster, "(yss)": #LfOnlineSocialAction, target,
 *   text (nick "social")
 * @LF_ONLINE_OPCODE_MODERATE: client (U16.2): a staff command, "(ysus)":
 *   #LfOnlineModAction, target, minutes, text (nick "moderate")
 * @LF_ONLINE_OPCODE_CHAT_LINE: server (U16.2): a chat line delivered,
 *   "(ysssxt)": #LfOnlineChatChannel, sender display name, target (the
 *   whisper's other side, the channel), text, Unix time, the sender's
 *   entity id or 0 (nick "chat-line")
 * @LF_ONLINE_OPCODE_EMOTE_SHOWN: server (U16.2): an emote seen,
 *   "(tsys)": entity id, actor display name, #LfOnlineEmote, target
 *   display name (nick "emote-shown")
 * @LF_ONLINE_OPCODE_ROLL_RESULT: server (U16.2): a roll, "(tsuuu)":
 *   entity id, display name, lowest, highest, result (nick "roll-result")
 * @LF_ONLINE_OPCODE_ROSTER: server (U16.2): who is online,
 *   "(a(ssstyy))": entries of display name, room key, guild tag, entity
 *   id, #LfOnlineRole, #LfOnlineRosterFlags (nick "roster")
 * @LF_ONLINE_OPCODE_PRESENCE: server (U16.2): one roster change,
 *   "(y(ssstyy))": #LfOnlinePresenceKind and the entry (nick "presence")
 * @LF_ONLINE_OPCODE_FRIENDS: server (U16.2): the friend and ignore list,
 *   "(a(sysb))": display name, #LfOnlineFriendState, room key ("" when
 *   unknown), online (nick "friends")
 * @LF_ONLINE_OPCODE_SOCIAL_EVENT: server (U16.2): a social event,
 *   "(yss)": #LfOnlineSocialEvent, display name, text (nick
 *   "social-event")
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
 * @LF_ONLINE_OPCODE_TARGET: client (U16.4): what the player targets now,
 *   for its group's /assist, "(yssddd)": #LfMultiboxTargetKind, a foe's
 *   name, a member's account, the foe's position x, y, z in the room's
 *   frame (nick "target")
 * @LF_ONLINE_OPCODE_MEMBER_TARGET: server (U16.4): what a member of the
 *   player's group targets, "(ssyssddd)": the member's account, the room
 *   the server has it in, then the fields of %LF_ONLINE_OPCODE_TARGET
 *   (nick "member-target")
 * @LF_ONLINE_OPCODE_COMMAND: client: a slash command for the server's
 *   mods, "(ts)": request id, the line without its slash (nick
 *   "command"; M16 U16.5)
 * @LF_ONLINE_OPCODE_RULE: client: evaluate a server-authoritative rule,
 *   "(tsa{sv})": request id, a formula hook nick, the formula's scalar
 *   fields (nick "rule"; M16 U16.5)
 * @LF_ONLINE_OPCODE_MODS: server: the server's mod manifest, sent before
 *   the welcome, "(a(sssas)asa(ss))": the mods (id, version,
 *   description, required client mods "ID" or "ID >= VERSION"), the
 *   rule hook nicks the server decides, the player commands (name,
 *   help) (nick "mods"; M16 U16.5)
 * @LF_ONLINE_OPCODE_RULE_RESULT: server: a rule's value, "(tbv)": request
 *   id, whether the server decided it, the value (x, d or b) (nick
 *   "rule-result"; M16 U16.5)
 * @LF_ONLINE_OPCODE_COMMAND_RESULT: server: a command's answer, "(tbs)":
 *   request id, success, the output (nick "command-result"; M16 U16.5)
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
 * @LF_ONLINE_OPCODE_TRADE_STATE: server (M18): the player's trade,
 *   "(tussxa(sa{sv})xa(sa{sv})bbs)": trade id, #LfTradeState, partner
 *   account, partner name, the player's gold and items (market item id,
 *   state), the partner's gold and items, the player's and the partner's
 *   confirmation, a message (nick "trade-state")
 * @LF_ONLINE_OPCODE_MARKET_REPLY: server (M18): "(tuua{sv})": the request
 *   id (0 for a pushed notice), #LfMarketAction, #LfMarketStatus, the body
 *   (nick "market-reply")
 * @LF_ONLINE_OPCODE_CRAFT: client (M18, U18.2): a craft request,
 *   "(tua{sv})": the client's request id (nonzero), #LfCraftAction, its
 *   arguments (nick "craft")
 * @LF_ONLINE_OPCODE_CRAFT_REPLY: server (M18, U18.2): "(tuua{sv})": the
 *   request id (0 for a pushed notice), #LfCraftAction, #LfMarketStatus,
 *   the body (nick "craft-reply")
 * @LF_ONLINE_OPCODE_ESTATE_REPLY: server (M18 U18.3): the answer to an
 *   estate request, "(tuua{sv})": its request id, the action, the
 *   #LfOnlineEstateStatus and the result (nick "estate-reply")
 * @LF_ONLINE_OPCODE_FINDER: client (U19.1): a group finder request,
 *   "(yyiiuus)": #LfFinderCommand, #LfFinderKind, map x, map y, delve
 *   tier, role mask, text (lf-online-finder.h) (nick "finder")
 * @LF_ONLINE_OPCODE_FINDER_STATE: server (U19.1): the player's queue,
 *   proposal or instance (lf-online-finder.h) (nick "finder-state")
 * @LF_ONLINE_OPCODE_FINDER_EVENT: server (U19.1): something happened in
 *   the group finder, "(ysssu)": #LfFinderEventKind, who, activity,
 *   text, number (nick "finder-event")
 * @LF_ONLINE_OPCODE_PVP: client (M19 U19.2): a PvP request, "(yssu)":
 *   #LfPvpCommand, target, text, number (nick "pvp")
 * @LF_ONLINE_OPCODE_PVP_STATE: server (U19.2): the player's duel, queue
 *   and match, %LF_PVP_STATE_TYPE (nick "pvp-state")
 * @LF_ONLINE_OPCODE_PVP_EVENT: server (U19.2): something happened in PvP,
 *   "(yssi)": #LfPvpEventKind, name, text, number (nick "pvp-event")
 * @LF_ONLINE_OPCODE_PVP_SCOREBOARD: server (U19.2): a match's scoreboard,
 *   %LF_PVP_SCOREBOARD_TYPE (nick "pvp-scoreboard")
 * @LF_ONLINE_OPCODE_PVP_RATINGS: server (U19.2): the season's ratings and
 *   the player's tally, %LF_PVP_RATINGS_TYPE (nick "pvp-ratings")
 * @LF_ONLINE_OPCODE_LOOKS: client (M21 integration, transmog): what the
 *   player's worn items look like, "(a(ss))": one entry per equipped
 *   slot, the #LfEquipSlot nick and the appearance id drawn there (a
 *   transmogrified look, a "hidden." look, or the item's own), at most
 *   %LF_ONLINE_MAX_LOOKS (nick "looks")
 * @LF_ONLINE_OPCODE_PEER_LOOKS: server (M21 integration): another
 *   player's worn looks, "(ta(ss))": the body's entity id and the entries
 *   of #LF_ONLINE_OPCODE_LOOKS (nick "peer-looks")
 * @LF_ONLINE_OPCODE_DATAGRAM_REQUEST: client (the gaps unit): asks for
 *   the datagram channel of the room state, "(b)": %TRUE to ask, %FALSE
 *   to give it up (nick "datagram-request")
 * @LF_ONLINE_OPCODE_DATAGRAM_STATUS: client (the gaps unit): the
 *   datagram channel's state on the client, "(us)": 1 up, 0 down (the
 *   room state goes back to the TLS stream) and why (nick
 *   "datagram-status")
 * @LF_ONLINE_OPCODE_DATAGRAM_OFFER: server (the gaps unit): the datagram
 *   channel issued after the log-in, "(qssssxy)": the UDP port, the
 *   identity of the server's DTLS certificate
 *   (%LF_ONLINE_DATAGRAM_IDENTITY), that certificate (PEM, the client's
 *   only trust anchor for it), the client certificate issued to this
 *   session (PEM, the account as its name, short-lived; the server's
 *   only trust anchor for this peer), its private key (PEM), and when
 *   the certificate expires (Unix seconds), and the address family to
 *   reach the port with (0 any, 4 IPv4, 6 IPv6); port 0 refuses (nick
 *   "datagram-offer")
 * @LF_ONLINE_OPCODE_TARGET_UNIT: client (tab targeting): what the player
 *   targets now by the realm's id, "(yt)": #LfOnlineUnitTargetKind and the
 *   realm entity id of a foe or a player of the player's room (0 with
 *   none); the server checks it is in the room (nick "target-unit")
 * @LF_ONLINE_OPCODE_UNIT_TARGET: server (tab targeting): what another
 *   player of the room targets, "(tyt)": that player's body entity id,
 *   then the fields of %LF_ONLINE_OPCODE_TARGET_UNIT (nick "unit-target")
 * @LF_ONLINE_OPCODE_CHAT_LINKED: client (the gaps unit, G4): a chat line
 *   with item links, "(yssaa{sv})": as #LF_ONLINE_OPCODE_CHAT, then the
 *   links (at most %LF_ONLINE_CHAT_MAX_LINKS): "state" a{sv} (the item's
 *   saved state), "name" s; the text names each as "[item:N]" (nick
 *   "chat-linked")
 * @LF_ONLINE_OPCODE_CHAT_LINKED_LINE: server (the gaps unit, G4): a chat
 *   line with the links the server checked, "(ysssxtaa{sv})": as
 *   #LF_ONLINE_OPCODE_CHAT_LINE, then the links (nick
 *   "chat-linked-line")
 * @LF_ONLINE_OPCODE_GUILDS: client (the gaps unit, G4): the offline
 *   character's guilds to bring over, "(ua(sus))": the layout version
 *   (%LF_WORLD_GUILDS_VERSION), per guild its name, rank and rank title
 *   (nick "guilds")
 * @LF_ONLINE_OPCODE_CARD_GUILDS: server (the gaps unit, G4): the guilds
 *   of an inspect card's player, "(sa(sus))", sent after
 *   #LF_ONLINE_OPCODE_CARD (nick "card-guilds")
 * @LF_ONLINE_OPCODE_VAULT: server (the gaps unit, G4): the realm
 *   character's bank vault, "(a(tsyuay))": realm id, name, tier, value,
 *   saved state per item (nick "vault")
 *
 * The operation of a message.  Values 1 .. 63 travel from the client to
 * the server, 64 .. 127 from the server to the client; values are
 * append-only (later units add theirs at the end of each range; the
 * milestone integrations number parallel units consecutively in unit
 * order).
 */
typedef enum {
	LF_ONLINE_OPCODE_HELLO = 1,
	LF_ONLINE_OPCODE_INPUT = 2,
	LF_ONLINE_OPCODE_ENTER = 3,
	LF_ONLINE_OPCODE_ACK = 4,
	LF_ONLINE_OPCODE_PING = 5,
	LF_ONLINE_OPCODE_BYE = 6,
	/* U16.2: presence */
	LF_ONLINE_OPCODE_APPEARANCE = 7,
	LF_ONLINE_OPCODE_CHAT = 8,
	LF_ONLINE_OPCODE_EMOTE = 9,
	LF_ONLINE_OPCODE_ROLL = 10,
	LF_ONLINE_OPCODE_SOCIAL = 11,
	LF_ONLINE_OPCODE_MODERATE = 12,
	/* U16.3 parties and raid groups */
	LF_ONLINE_OPCODE_PARTY = 13,
	LF_ONLINE_OPCODE_VITALS = 14,
	LF_ONLINE_OPCODE_KILL = 15,
	LF_ONLINE_OPCODE_LOOT = 16,
	/* U16.4 multiboxing */
	LF_ONLINE_OPCODE_TARGET = 17,
	/* M16 (U16.5): server-side mods */
	LF_ONLINE_OPCODE_COMMAND = 18,
	LF_ONLINE_OPCODE_RULE = 19,
	/* M17 (U17.1): the shared world */
	LF_ONLINE_OPCODE_WORLD_ACTION = 20,
	LF_ONLINE_OPCODE_IMPORT = 21,
	LF_ONLINE_OPCODE_MAIL = 22,
	LF_ONLINE_OPCODE_CLOUD = 23,
	/* M18 (U18.1): player trade and the auction houses */
	LF_ONLINE_OPCODE_TRADE = 24,
	LF_ONLINE_OPCODE_MARKET = 25,
	/* M18 (U18.2): online professions and crafting orders */
	LF_ONLINE_OPCODE_CRAFT = 26,
	/* M18 (U18.3): the realm's estate */
	LF_ONLINE_OPCODE_ESTATE = 27,
	/* M19 (U19.1): the group finder */
	LF_ONLINE_OPCODE_FINDER = 28,
	/* M19 (U19.2): player against player */
	LF_ONLINE_OPCODE_PVP = 29,
	/* M21 integration: the transmog looks of the worn items */
	LF_ONLINE_OPCODE_LOOKS = 30,
	/* the gaps unit: the datagram channel */
	LF_ONLINE_OPCODE_DATAGRAM_REQUEST = 31,
	LF_ONLINE_OPCODE_DATAGRAM_STATUS = 32,
	/* tab targeting: the player's target by the realm's id */
	LF_ONLINE_OPCODE_TARGET_UNIT = 33,
	/* the gaps unit (G4): chat item links */
	LF_ONLINE_OPCODE_CHAT_LINKED = 34,
	/* the gaps unit (G4): Daggerfall's guilds on the realm character */
	LF_ONLINE_OPCODE_GUILDS = 35,
	LF_ONLINE_OPCODE_WELCOME = 64,
	LF_ONLINE_OPCODE_REFUSE = 65,
	LF_ONLINE_OPCODE_STATE = 66,
	LF_ONLINE_OPCODE_PONG = 67,
	LF_ONLINE_OPCODE_NOTICE = 68,
	/* U16.2: presence */
	LF_ONLINE_OPCODE_CHAT_LINE = 69,
	LF_ONLINE_OPCODE_EMOTE_SHOWN = 70,
	LF_ONLINE_OPCODE_ROLL_RESULT = 71,
	LF_ONLINE_OPCODE_ROSTER = 72,
	LF_ONLINE_OPCODE_PRESENCE = 73,
	LF_ONLINE_OPCODE_FRIENDS = 74,
	LF_ONLINE_OPCODE_SOCIAL_EVENT = 75,
	/* U16.3 parties and raid groups */
	LF_ONLINE_OPCODE_PARTY_STATE = 76,
	LF_ONLINE_OPCODE_PARTY_EVENT = 77,
	LF_ONLINE_OPCODE_LOOT_ROLL = 78,
	LF_ONLINE_OPCODE_LOOT_AWARD = 79,
	LF_ONLINE_OPCODE_CREDIT = 80,
	/* U16.4 multiboxing */
	LF_ONLINE_OPCODE_MEMBER_TARGET = 81,
	/* M16 (U16.5): server-side mods */
	LF_ONLINE_OPCODE_MODS = 82,
	LF_ONLINE_OPCODE_RULE_RESULT = 83,
	LF_ONLINE_OPCODE_COMMAND_RESULT = 84,
	/* M17 (U17.1): the shared world */
	LF_ONLINE_OPCODE_CLOCK = 85,
	LF_ONLINE_OPCODE_WORLD_EVENT = 86,
	LF_ONLINE_OPCODE_CONTENTS = 87,
	LF_ONLINE_OPCODE_GRANT = 88,
	LF_ONLINE_OPCODE_RECEIPT = 89,
	LF_ONLINE_OPCODE_CHARACTER = 90,
	LF_ONLINE_OPCODE_CARD = 91,
	LF_ONLINE_OPCODE_MAILBOX = 92,
	LF_ONLINE_OPCODE_CLOUD_LIST = 93,
	LF_ONLINE_OPCODE_CLOUD_SAVE = 94,
	LF_ONLINE_OPCODE_WEATHER = 95,
	LF_ONLINE_OPCODE_JOURNEY = 96,
	/* M18 (U18.1): player trade and the auction houses */
	LF_ONLINE_OPCODE_TRADE_STATE = 97,
	LF_ONLINE_OPCODE_MARKET_REPLY = 98,
	/* M18 (U18.2): online professions and crafting orders */
	LF_ONLINE_OPCODE_CRAFT_REPLY = 99,
	/* M18 (U18.3): the realm's estate */
	LF_ONLINE_OPCODE_ESTATE_REPLY = 100,
	/* M19 (U19.1): the group finder */
	LF_ONLINE_OPCODE_FINDER_STATE = 101,
	LF_ONLINE_OPCODE_FINDER_EVENT = 102,
	/* M19 (U19.2): player against player */
	LF_ONLINE_OPCODE_PVP_STATE = 103,
	LF_ONLINE_OPCODE_PVP_EVENT = 104,
	LF_ONLINE_OPCODE_PVP_SCOREBOARD = 105,
	LF_ONLINE_OPCODE_PVP_RATINGS = 106,
	/* M21 integration: another player's worn looks */
	LF_ONLINE_OPCODE_PEER_LOOKS = 107,
	/* the gaps unit: the datagram channel */
	LF_ONLINE_OPCODE_DATAGRAM_OFFER = 108,
	/* tab targeting: another player's target by the realm's id */
	LF_ONLINE_OPCODE_UNIT_TARGET = 109,
	/* the gaps unit (G4): chat item links */
	LF_ONLINE_OPCODE_CHAT_LINKED_LINE = 110,
	/* the gaps unit (G4): an inspect card's guilds */
	LF_ONLINE_OPCODE_CARD_GUILDS = 111,
	/* the gaps unit (G4): the realm character's bank vault */
	LF_ONLINE_OPCODE_VAULT = 112
} LfOnlineOpcode;

GType lf_online_opcode_get_type(void) G_GNUC_CONST;
#define LF_TYPE_ONLINE_OPCODE (lf_online_opcode_get_type())

/**
 * LfOnlineUnitTargetKind:
 * @LF_ONLINE_UNIT_TARGET_NONE: nothing targeted (nick "none")
 * @LF_ONLINE_UNIT_TARGET_FOE: a realm foe by its entity id (nick "foe")
 * @LF_ONLINE_UNIT_TARGET_PLAYER: a player's body by its entity id (nick
 *   "player")
 *
 * What %LF_ONLINE_OPCODE_TARGET_UNIT names (tab targeting).
 */
typedef enum {
	LF_ONLINE_UNIT_TARGET_NONE,
	LF_ONLINE_UNIT_TARGET_FOE,
	LF_ONLINE_UNIT_TARGET_PLAYER
} LfOnlineUnitTargetKind;

GType lf_online_unit_target_kind_get_type(void) G_GNUC_CONST;
#define LF_TYPE_ONLINE_UNIT_TARGET_KIND (lf_online_unit_target_kind_get_type())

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
 * @LF_ONLINE_REFUSAL_CLIENT_MODS: the server requires client mods this
 *   game does not have (or has in an older version); the client refuses
 *   itself after the server's mod manifest (nick "client-mods"; M16
 *   U16.5)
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
	LF_ONLINE_REFUSAL_INVALID_NAME,
	LF_ONLINE_REFUSAL_CLIENT_MODS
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
 * realm's bots (M17 U17.3): a client may mark its name.  Bit 27, above
 * the look, pose, party slot, role and guest bits of
 * lf_online_player_flags_pack() (U16.2).
 */
#define LF_ONLINE_PLAYER_FLAG_BOT (1u << 27)

/**
 * LfOnlineEntityKind:
 * @LF_ONLINE_ENTITY_PLAYER: a player's body (nick "player")
 * @LF_ONLINE_ENTITY_FOE: a foe (nick "foe")
 * @LF_ONLINE_ENTITY_DOOR: a door or another moving object (nick "door")
 * @LF_ONLINE_ENTITY_LOOT: a loot pile or container (nick "loot")
 * @LF_ONLINE_ENTITY_OBJECT: anything else a room publishes (nick "object")
 * @LF_ONLINE_ENTITY_NPC: a non-combatant person standing in the room (a
 *   business's staff; flags: its look, lf_staff_npc_pack_look(); nick
 *   "npc"; the gaps unit G2)
 * @LF_ONLINE_ENTITY_PROP: a piece of furniture (flags: its model id;
 *   nick "prop"; G2)
 *
 * What a replicated entity is: the first field of its public state
 * (lf_online_entity_state_new()).
 */
typedef enum {
	LF_ONLINE_ENTITY_PLAYER,
	LF_ONLINE_ENTITY_FOE,
	LF_ONLINE_ENTITY_DOOR,
	LF_ONLINE_ENTITY_LOOT,
	LF_ONLINE_ENTITY_OBJECT,
	LF_ONLINE_ENTITY_NPC,
	LF_ONLINE_ENTITY_PROP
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
 * Parses a room key: "exterior:X,Y", "dungeon:X,Y", "dungeon:X,Y:TAG"
 * (M19: an instance of the dungeon at the pixel: a group finder
 * instance, an online gate's Oblivion plane, a super dungeon's wing; TAG
 * as lf_online_instance_tag_is_valid()), "interior:X,Y:BX,BY:R" or
 * "interior:custom:NAME", with the map pixel inside Daggerfall's 1000 x
 * 500 map, block numbers and the record below 1024, and a custom name of
 * 1 to 64 letters, digits, '_', '-' or '.'.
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

/* ------------------------------------------------------------------ */
/* M16 (U16.5): server-side mods                                      */

/**
 * lf_online_mod_id_is_valid:
 * @id: (nullable): a mod id
 *
 * Returns: %TRUE for 1 to %LF_ONLINE_MAX_MOD_ID ASCII letters, digits,
 *   '_', '-' or '.', not starting with '.'
 */
gboolean
lf_online_mod_id_is_valid(const gchar *id);

/**
 * lf_online_command_name_is_valid:
 * @name: (nullable): a command name, without the slash
 *
 * Returns: %TRUE for 1 to 32 lower-case ASCII letters, digits, '-' or
 *   '_', starting with a letter (the rule of the game's slash commands)
 */
gboolean
lf_online_command_name_is_valid(const gchar *name);

/**
 * lf_online_mod_version_compare:
 * @a: a dotted version ("1.2.0"; missing parts count as 0)
 * @b: another version
 *
 * Compares numerically part by part; a part that is not a number
 * compares as 0.
 *
 * Returns: less than, equal to or greater than 0 as @a is older, equal
 *   or newer than @b
 */
gint
lf_online_mod_version_compare(
	const gchar *a,
	const gchar *b
);

/**
 * lf_online_mod_requirement_parse:
 * @text: (nullable): "ID" or "ID >= VERSION"
 * @id: (out) (optional) (transfer full): the mod id
 * @min_version: (out) (optional) (transfer full) (nullable): the oldest
 *   version accepted, %NULL for any
 *
 * The form of a server mod's required client mods (mod.yaml
 * `server: required-client-mods:` and the mods message).
 *
 * Returns: %TRUE when @text is a valid requirement
 */
gboolean
lf_online_mod_requirement_parse(
	const gchar  *text,
	gchar       **id,
	gchar       **min_version
);

/**
 * lf_online_rule_is_valid:
 * @hook: (nullable): a hook point nick
 *
 * Returns: %TRUE for a formula hook point a server may decide: every
 *   `formula-*` point except `formula-move-speed` (it runs every motor
 *   step; the server clamps movement itself)
 */
gboolean
lf_online_rule_is_valid(const gchar *hook);

/* --- U19.1: instances (a room per group) --- */

/**
 * LF_ONLINE_MAX_INSTANCE_TAG:
 *
 * The longest instance tag of a dungeon room key.
 */
#define LF_ONLINE_MAX_INSTANCE_TAG (48)

/**
 * lf_online_room_key_get_instance:
 * @key: a room key
 *
 * The instance tag of a dungeon instance's room key
 * ("dungeon:<x>,<y>:<tag>": the group finder's instances and M12's
 * delves, the Oblivion planes of world raids, the wings of super
 * dungeons; the tag is letters, digits, '-', '_' and '.').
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
 *   digits, '-', '_' or '.'
 */
gboolean
lf_online_instance_tag_is_valid(const gchar *tag);

/**
 * LF_ONLINE_OVERWORLD_ZONE:
 * The gaps unit G1: the replication zone every exterior room shares.
 * Exterior rooms publish their players and objects there in the
 * overworld frame (lf_online_room_to_overworld()), so interest crosses
 * map pixel borders; clients receive them back in their own room's frame.
 */
#define LF_ONLINE_OVERWORLD_ZONE "overworld"

/**
 * lf_online_room_frame_offset:
 * @from: a room key
 * @to: a room key
 * @out_offset: (out caller-allocates) (array fixed-size=3): what to add to
 *   a position in @from's frame for the same point in @to's frame
 *
 * The gaps unit G1: an exterior room's frame is its map pixel's fixed
 * frame (lf_overworld_get_pixel_frame_origin(): the south-west corner at
 * the world's height zero), so two exterior rooms' frames differ by
 * whole map pixels: ((from.x - to.x) * %LF_TERRAIN_SIZE, 0,
 * (from.y - to.y) * %LF_TERRAIN_SIZE).  A room and itself are 0 apart.
 *
 * Returns: %TRUE when both are exterior rooms or the same room; %FALSE
 *   (and a zero offset) when the frames are unrelated
 */
gboolean
lf_online_room_frame_offset(
	const gchar *from,
	const gchar *to,
	gdouble     *out_offset
);

/**
 * lf_online_room_to_overworld:
 * @room: a room key
 * @position: (array fixed-size=3): a position in @room's frame
 * @out_position: (out caller-allocates) (array fixed-size=3): the same
 *   point in the overworld frame (map pixel (0, 0)'s fixed frame) for an
 *   exterior room; @position unchanged for any other room
 *
 * Returns: %TRUE for an exterior room
 */
gboolean
lf_online_room_to_overworld(
	const gchar   *room,
	const gdouble *position,
	gdouble       *out_position
);

/**
 * lf_online_room_replication_zone:
 * @room: a room key
 *
 * Returns: (transfer none): the replication zone of @room:
 *   %LF_ONLINE_OVERWORLD_ZONE for an exterior room, @room itself otherwise
 */
const gchar *
lf_online_room_replication_zone(const gchar *room);

G_END_DECLS

#endif /* LF_ONLINE_PROTOCOL_H */
