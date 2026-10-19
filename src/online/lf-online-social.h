/*
 * lf-online-social.h - the vocabulary of online presence: chat channels,
 * emotes, roles, social and staff actions, the player body's flags
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M16 unit U16.2.  The enums of the presence messages of the wire
 * (lf-online-protocol.h, opcodes 7 .. 12 and 69 .. 75) and the helpers
 * both sides share: the text check every chat line passes, channel
 * names, the packing of a player body's look into its replicated
 * flags, the emotes' words.  See docs/online/presence.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_ONLINE_SOCIAL_H
#define LF_ONLINE_SOCIAL_H

#include <glib-object.h>

#include "lf-types.h"
#include "lf-enums.h"

G_BEGIN_DECLS

/**
 * LF_ONLINE_MAX_CHAT:
 * The longest chat line on the wire, in bytes (the server's
 * `chat-max-length` limits it further, in characters).
 */
#define LF_ONLINE_MAX_CHAT (512)

/**
 * LF_ONLINE_MAX_CHANNEL_NAME:
 * The longest custom channel name, in bytes
 * (lf_online_channel_name_normalize()).
 */
#define LF_ONLINE_MAX_CHANNEL_NAME (24)

/**
 * LF_ONLINE_MAX_GUILD_TAG:
 * The longest guild tag of a roster entry and a name plate, in bytes:
 * since the gaps unit (G4) the realm character's highest Daggerfall
 * guild title ("TITLE, GUILD"), cut to it (8 before).
 */
#define LF_ONLINE_MAX_GUILD_TAG (64)

/**
 * LF_ONLINE_MAX_REASON:
 * The longest reason of a report, a mute or a kick, in bytes.
 */
#define LF_ONLINE_MAX_REASON (512)

/**
 * LfOnlineChatChannel:
 * @LF_ONLINE_CHAT_SAY: the room, within the server's `say-distance`
 * @LF_ONLINE_CHAT_YELL: the whole room
 * @LF_ONLINE_CHAT_WHISPER: one player (the target is a display name)
 * @LF_ONLINE_CHAT_PARTY: the sender's party (U16.3's groups; refused
 *   without one)
 * @LF_ONLINE_CHAT_REALM: everyone on the realm who joined "realm"
 * @LF_ONLINE_CHAT_TRADE: everyone who joined "trade"
 * @LF_ONLINE_CHAT_CUSTOM: a channel joined with /join (the target is its
 *   name)
 * @LF_ONLINE_CHAT_SYSTEM: the client's own lines (notices, emotes and
 *   rolls in the chat log); never sent by a client
 * @LF_ONLINE_CHAT_REGION: everyone whose room lies in the sender's
 *   region of the Iliac Bay (the region of the room's map pixel on the
 *   server's map; refused where the realm has no map or the room has no
 *   pixel); no joining (the gaps unit, appended after
 *   %LF_ONLINE_CHAT_SYSTEM: use lf_online_chat_channel_is_sendable())
 *
 * Where a chat line goes.  Values are append-only.
 */
typedef enum {
	LF_ONLINE_CHAT_SAY,
	LF_ONLINE_CHAT_YELL,
	LF_ONLINE_CHAT_WHISPER,
	LF_ONLINE_CHAT_PARTY,
	LF_ONLINE_CHAT_REALM,
	LF_ONLINE_CHAT_TRADE,
	LF_ONLINE_CHAT_CUSTOM,
	LF_ONLINE_CHAT_SYSTEM,
	/* the gaps unit (M15 .. M17) */
	LF_ONLINE_CHAT_REGION
} LfOnlineChatChannel;

GType lf_online_chat_channel_get_type(void) G_GNUC_CONST;
#define LF_TYPE_ONLINE_CHAT_CHANNEL (lf_online_chat_channel_get_type())

/**
 * lf_online_chat_channel_is_sendable:
 * @channel: an #LfOnlineChatChannel value (any number)
 *
 * Whether a client may send a chat line on @channel: every channel but
 * %LF_ONLINE_CHAT_SYSTEM and values past the last one (the region
 * channel was appended after the system one).
 *
 * Returns: %TRUE for a channel a player speaks on
 */
gboolean
lf_online_chat_channel_is_sendable(gint channel);

/**
 * LfOnlineEmote:
 * @LF_ONLINE_EMOTE_NONE: no emote (a body's flags: no pose)
 * @LF_ONLINE_EMOTE_WAVE: /wave
 * @LF_ONLINE_EMOTE_BOW: /bow
 * @LF_ONLINE_EMOTE_DANCE: /dance
 * @LF_ONLINE_EMOTE_CHEER: /cheer
 * @LF_ONLINE_EMOTE_LAUGH: /laugh
 * @LF_ONLINE_EMOTE_POINT: /point
 * @LF_ONLINE_EMOTE_SALUTE: /salute
 * @LF_ONLINE_EMOTE_KNEEL: /kneel
 * @LF_ONLINE_EMOTE_SIT: /sit
 * @LF_ONLINE_EMOTE_CRY: /cry
 * @LF_ONLINE_EMOTE_SHRUG: /shrug
 * @LF_ONLINE_EMOTE_CLAP: /clap
 * @LF_ONLINE_EMOTE_THANK: /thank
 * @LF_ONLINE_EMOTE_FLEX: /flex
 *
 * The emotes; the nick is the slash command.  Values are append-only
 * (they travel in a body's flags).
 */
typedef enum {
	LF_ONLINE_EMOTE_NONE,
	LF_ONLINE_EMOTE_WAVE,
	LF_ONLINE_EMOTE_BOW,
	LF_ONLINE_EMOTE_DANCE,
	LF_ONLINE_EMOTE_CHEER,
	LF_ONLINE_EMOTE_LAUGH,
	LF_ONLINE_EMOTE_POINT,
	LF_ONLINE_EMOTE_SALUTE,
	LF_ONLINE_EMOTE_KNEEL,
	LF_ONLINE_EMOTE_SIT,
	LF_ONLINE_EMOTE_CRY,
	LF_ONLINE_EMOTE_SHRUG,
	LF_ONLINE_EMOTE_CLAP,
	LF_ONLINE_EMOTE_THANK,
	LF_ONLINE_EMOTE_FLEX
} LfOnlineEmote;

GType lf_online_emote_get_type(void) G_GNUC_CONST;
#define LF_TYPE_ONLINE_EMOTE (lf_online_emote_get_type())

/**
 * LF_ONLINE_EMOTE_LAST:
 * The highest emote value.
 */
#define LF_ONLINE_EMOTE_LAST (LF_ONLINE_EMOTE_FLEX)

/**
 * LfOnlineRole:
 * @LF_ONLINE_ROLE_PLAYER: a player
 * @LF_ONLINE_ROLE_MODERATOR: may kick, mute, unmute, announce and read
 *   reports
 * @LF_ONLINE_ROLE_ADMIN: also bans, unbans and gives roles
 *
 * An account's role, kept in its profile (nick: the stored "role").
 */
typedef enum {
	LF_ONLINE_ROLE_PLAYER,
	LF_ONLINE_ROLE_MODERATOR,
	LF_ONLINE_ROLE_ADMIN
} LfOnlineRole;

GType lf_online_role_get_type(void) G_GNUC_CONST;
#define LF_TYPE_ONLINE_ROLE (lf_online_role_get_type())

/**
 * LfOnlineSocialAction:
 * @LF_ONLINE_SOCIAL_FRIEND_REQUEST: ask a player (display name) to be
 *   friends; mutual requests make friends at once
 * @LF_ONLINE_SOCIAL_FRIEND_ACCEPT: accept a request
 * @LF_ONLINE_SOCIAL_FRIEND_REMOVE: decline a request, withdraw one, or
 *   end a friendship
 * @LF_ONLINE_SOCIAL_IGNORE: hide a player's chat, emotes, rolls and
 *   friend requests
 * @LF_ONLINE_SOCIAL_UNIGNORE: stop ignoring
 * @LF_ONLINE_SOCIAL_JOIN: join a channel (the target is its name)
 * @LF_ONLINE_SOCIAL_LEAVE: leave a channel
 * @LF_ONLINE_SOCIAL_REPORT: report a player to the staff (the text is
 *   the reason)
 * @LF_ONLINE_SOCIAL_ROSTER: ask for the whole roster again
 *
 * The social requests (opcode "social").  Values are append-only.
 */
typedef enum {
	LF_ONLINE_SOCIAL_FRIEND_REQUEST,
	LF_ONLINE_SOCIAL_FRIEND_ACCEPT,
	LF_ONLINE_SOCIAL_FRIEND_REMOVE,
	LF_ONLINE_SOCIAL_IGNORE,
	LF_ONLINE_SOCIAL_UNIGNORE,
	LF_ONLINE_SOCIAL_JOIN,
	LF_ONLINE_SOCIAL_LEAVE,
	LF_ONLINE_SOCIAL_REPORT,
	LF_ONLINE_SOCIAL_ROSTER
} LfOnlineSocialAction;

GType lf_online_social_action_get_type(void) G_GNUC_CONST;
#define LF_TYPE_ONLINE_SOCIAL_ACTION (lf_online_social_action_get_type())

/**
 * LfOnlineModAction:
 * @LF_ONLINE_MOD_KICK: remove a player from the realm (moderator)
 * @LF_ONLINE_MOD_MUTE: silence a player for some minutes (moderator)
 * @LF_ONLINE_MOD_UNMUTE: lift a mute (moderator)
 * @LF_ONLINE_MOD_BAN: ban an account and remove it (admin)
 * @LF_ONLINE_MOD_UNBAN: lift a ban, by account id (admin)
 * @LF_ONLINE_MOD_ROLE: give an account a role; the text is the role's
 *   nick (admin)
 * @LF_ONLINE_MOD_ANNOUNCE: a notice to every player (moderator)
 * @LF_ONLINE_MOD_REPORTS: list the open reports (moderator)
 * @LF_ONLINE_MOD_CLOSE_REPORT: close a report, the target is its number
 *   (moderator)
 *
 * The staff commands (opcode "moderate"); the server checks the
 * sender's role for every one.  Values are append-only.
 */
typedef enum {
	LF_ONLINE_MOD_KICK,
	LF_ONLINE_MOD_MUTE,
	LF_ONLINE_MOD_UNMUTE,
	LF_ONLINE_MOD_BAN,
	LF_ONLINE_MOD_UNBAN,
	LF_ONLINE_MOD_ROLE,
	LF_ONLINE_MOD_ANNOUNCE,
	LF_ONLINE_MOD_REPORTS,
	LF_ONLINE_MOD_CLOSE_REPORT
} LfOnlineModAction;

GType lf_online_mod_action_get_type(void) G_GNUC_CONST;
#define LF_TYPE_ONLINE_MOD_ACTION (lf_online_mod_action_get_type())

/**
 * LfOnlinePresenceKind:
 * @LF_ONLINE_PRESENCE_JOINED: a player logged in
 * @LF_ONLINE_PRESENCE_LEFT: a player logged out
 * @LF_ONLINE_PRESENCE_CHANGED: a player's room, role or flags changed
 *
 * What a "presence" message says about its roster entry.
 */
typedef enum {
	LF_ONLINE_PRESENCE_JOINED,
	LF_ONLINE_PRESENCE_LEFT,
	LF_ONLINE_PRESENCE_CHANGED
} LfOnlinePresenceKind;

GType lf_online_presence_kind_get_type(void) G_GNUC_CONST;
#define LF_TYPE_ONLINE_PRESENCE_KIND (lf_online_presence_kind_get_type())

/**
 * LfOnlineFriendState:
 * @LF_ONLINE_FRIEND_OUTGOING: a request this player sent
 * @LF_ONLINE_FRIEND_INCOMING: a request this player received
 * @LF_ONLINE_FRIEND_FRIEND: friends
 * @LF_ONLINE_FRIEND_IGNORED: a player this one ignores
 *
 * An entry of the friend and ignore list.
 */
typedef enum {
	LF_ONLINE_FRIEND_OUTGOING,
	LF_ONLINE_FRIEND_INCOMING,
	LF_ONLINE_FRIEND_FRIEND,
	LF_ONLINE_FRIEND_IGNORED
} LfOnlineFriendState;

GType lf_online_friend_state_get_type(void) G_GNUC_CONST;
#define LF_TYPE_ONLINE_FRIEND_STATE (lf_online_friend_state_get_type())

/**
 * LfOnlineSocialEvent:
 * @LF_ONLINE_SOCIAL_EVENT_FRIEND_REQUEST: someone asks to be friends
 * @LF_ONLINE_SOCIAL_EVENT_FRIEND_ADDED: a friendship began
 * @LF_ONLINE_SOCIAL_EVENT_FRIEND_REMOVED: a friendship or request ended
 * @LF_ONLINE_SOCIAL_EVENT_FRIEND_ONLINE: a friend logged in
 * @LF_ONLINE_SOCIAL_EVENT_FRIEND_OFFLINE: a friend logged out
 * @LF_ONLINE_SOCIAL_EVENT_MUTED: the staff muted this player (the text
 *   says until when and why)
 * @LF_ONLINE_SOCIAL_EVENT_UNMUTED: the mute ended
 * @LF_ONLINE_SOCIAL_EVENT_CHANNEL_JOINED: this player joined a channel
 * @LF_ONLINE_SOCIAL_EVENT_CHANNEL_LEFT: this player left a channel
 * @LF_ONLINE_SOCIAL_EVENT_REFUSED: a request was refused (the text says
 *   why)
 *
 * The events of a "social-event" message.
 */
typedef enum {
	LF_ONLINE_SOCIAL_EVENT_FRIEND_REQUEST,
	LF_ONLINE_SOCIAL_EVENT_FRIEND_ADDED,
	LF_ONLINE_SOCIAL_EVENT_FRIEND_REMOVED,
	LF_ONLINE_SOCIAL_EVENT_FRIEND_ONLINE,
	LF_ONLINE_SOCIAL_EVENT_FRIEND_OFFLINE,
	LF_ONLINE_SOCIAL_EVENT_MUTED,
	LF_ONLINE_SOCIAL_EVENT_UNMUTED,
	LF_ONLINE_SOCIAL_EVENT_CHANNEL_JOINED,
	LF_ONLINE_SOCIAL_EVENT_CHANNEL_LEFT,
	LF_ONLINE_SOCIAL_EVENT_REFUSED
} LfOnlineSocialEvent;

GType lf_online_social_event_get_type(void) G_GNUC_CONST;
#define LF_TYPE_ONLINE_SOCIAL_EVENT (lf_online_social_event_get_type())

/**
 * LfOnlineRosterFlags:
 * @LF_ONLINE_ROSTER_NONE: nothing
 * @LF_ONLINE_ROSTER_GUEST: a guest
 * @LF_ONLINE_ROSTER_FRIEND: a friend of the player receiving the entry
 * @LF_ONLINE_ROSTER_SAME_ROOM: in the receiver's room
 *
 * Marks of a roster entry, per receiver.
 */
typedef enum {
	LF_ONLINE_ROSTER_NONE = 0,
	LF_ONLINE_ROSTER_GUEST = 1 << 0,
	LF_ONLINE_ROSTER_FRIEND = 1 << 1,
	LF_ONLINE_ROSTER_SAME_ROOM = 1 << 2
} LfOnlineRosterFlags;

GType lf_online_roster_flags_get_type(void) G_GNUC_CONST;
#define LF_TYPE_ONLINE_ROSTER_FLAGS (lf_online_roster_flags_get_type())

/**
 * lf_online_text_is_clean:
 * @text: (nullable): a chat line, reason or name
 * @max_bytes: the longest allowed, in bytes
 *
 * UTF-8 within @max_bytes without control or format characters (no
 * line breaks, no bidirectional overrides, no zero-width tricks), so a
 * line shows as what it is.  Both sides check every chat text with it.
 *
 * Returns: %TRUE when @text is clean
 */
gboolean
lf_online_text_is_clean(
	const gchar *text,
	gsize        max_bytes
);

/**
 * lf_online_channel_name_normalize:
 * @name: (nullable): a channel name as typed
 *
 * Channel names are 1 to %LF_ONLINE_MAX_CHANNEL_NAME ASCII letters,
 * digits, '-' and '_', compared in lower case.
 *
 * Returns: (transfer full) (nullable): the name in lower case, %NULL when
 *   it is not a channel name
 */
gchar *
lf_online_channel_name_normalize(const gchar *name);

/**
 * lf_online_player_flags_pack:
 * @race: the body's race (%LF_RACE_NONE .. %LF_RACE_ARGONIAN)
 * @gender: its gender
 * @variant: its outfit 0 .. 3
 * @emote: the pose shown now, or %LF_ONLINE_EMOTE_NONE
 * @party_slot: the party colour slot, 0 for none (U16.3), up to 255
 * @role: the account's role (name plates mark the staff)
 * @guest: a guest
 *
 * The flags of a player's replicated body (lf_online_entity_state_new()):
 * bits 0 .. 3 the race, 4 .. 5 the gender, 6 .. 7 the outfit, 8 .. 15
 * the emote, 16 .. 23 the party slot, 24 .. 25 the role, 26 a guest;
 * 27 is %LF_ONLINE_PLAYER_FLAG_BOT (the server sets it on its bots, M17);
 * 28 .. 31 are reserved (zero).  Values out of range are clamped.
 *
 * Returns: the flags
 */
guint32
lf_online_player_flags_pack(
	LfRace          race,
	LfMobileGender  gender,
	guint           variant,
	LfOnlineEmote   emote,
	guint           party_slot,
	LfOnlineRole    role,
	gboolean        guest
);

/**
 * lf_online_player_flags_unpack:
 * @flags: a player body's flags
 * @race: (out) (optional): the race
 * @gender: (out) (optional): the gender
 * @variant: (out) (optional): the outfit
 * @emote: (out) (optional): the pose
 * @party_slot: (out) (optional): the party colour slot
 * @role: (out) (optional): the role
 * @guest: (out) (optional): a guest
 *
 * Reads lf_online_player_flags_pack()'s layout; values out of range
 * (another client's bad data) read as the defaults.
 *
 * Returns: %FALSE when a reserved bit is set (the fields are still read)
 */
gboolean
lf_online_player_flags_unpack(
	guint32          flags,
	LfRace          *race,
	LfMobileGender  *gender,
	guint           *variant,
	LfOnlineEmote   *emote,
	guint           *party_slot,
	LfOnlineRole    *role,
	gboolean        *guest
);

/**
 * lf_online_emote_describe:
 * @emote: an emote other than %LF_ONLINE_EMOTE_NONE
 * @actor: who does it
 * @target: (nullable): at whom ("" or %NULL for nobody)
 *
 * The line the chat log shows ("Wren waves at Dorn.").
 *
 * Returns: (transfer full): the line
 */
gchar *
lf_online_emote_describe(
	LfOnlineEmote  emote,
	const gchar   *actor,
	const gchar   *target
);

/**
 * lf_online_roll_parse:
 * @text: (nullable): "", "N" (1 .. N) or "N-M"
 * @low: (out): the lowest result
 * @high: (out): the highest result
 *
 * The argument of /roll; "" is 1-100.  At most 1000000.
 *
 * Returns: %TRUE when @text is a range
 */
gboolean
lf_online_roll_parse(
	const gchar *text,
	guint       *low,
	guint       *high
);

G_END_DECLS

#endif /* LF_ONLINE_SOCIAL_H */
