/*
 * lf-online-presence.h - the game's side of presence: the chat log, the
 * roster, friends, and the chat and staff commands
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M16 unit U16.2.  Every #LfOnlineClient owns one #LfOnlinePresence
 * (lf_online_client_get_presence()): the client hands it the presence
 * messages of the server (chat lines, emotes, rolls, the roster and its
 * changes, the friend list, social events), already validated; it keeps
 * them for the chat window, the roster window, the name plates and the
 * scripts, and sends the player's requests (chat lines, emotes, rolls,
 * friend and ignore changes, channels, reports, staff commands).  It
 * decides nothing: the server routes, limits and checks every request.
 * lf_online_presence_execute() parses a typed line ("/w Dorn hello",
 * "/wave", "hello") the way the chat window and the slash commands do.
 * See docs/online/presence.org and docs/manual/chat.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_ONLINE_PRESENCE_H
#define LF_ONLINE_PRESENCE_H

#include <glib-object.h>

#include "lf-types.h"
#include "online/lf-online-protocol.h"
#include "online/lf-online-social.h"

G_BEGIN_DECLS

/**
 * LF_ONLINE_PRESENCE_LOG_LINES:
 * How many chat lines the log keeps (the oldest go first).
 */
#define LF_ONLINE_PRESENCE_LOG_LINES (200)

/* ------------------------------------------------------------------ */
/* LfOnlineChatLine                                                   */

/**
 * LfOnlineChatLine:
 *
 * One line of the chat log: a message, an emote, a roll or a notice.
 * Reference-counted and immutable but for its hidden mark (a
 * "chat-received" hook handler may hide it).
 */
typedef struct _LfOnlineChatLine LfOnlineChatLine;

#define LF_TYPE_ONLINE_CHAT_LINE (lf_online_chat_line_get_type())

GType lf_online_chat_line_get_type(void) G_GNUC_CONST;

/**
 * lf_online_chat_line_new:
 * @channel: the channel (%LF_ONLINE_CHAT_SYSTEM for the client's own)
 * @sender: (nullable): the sender's display name ("" for the system)
 * @target: (nullable): a whisper's recipient, a custom channel's name
 * @text: the text
 * @time: Unix seconds
 * @entity: the sender's body, 0 for none
 * @outgoing: sent by this player
 *
 * Returns: (transfer full): a new line
 */
LfOnlineChatLine *
lf_online_chat_line_new(
	LfOnlineChatChannel  channel,
	const gchar         *sender,
	const gchar         *target,
	const gchar         *text,
	gint64               time,
	guint64              entity,
	gboolean             outgoing
);

/**
 * lf_online_chat_line_ref:
 * @self: a line
 *
 * Returns: (transfer full): @self
 */
LfOnlineChatLine *
lf_online_chat_line_ref(LfOnlineChatLine *self);

/**
 * lf_online_chat_line_unref:
 * @self: (transfer full): a line
 */
void
lf_online_chat_line_unref(LfOnlineChatLine *self);

/**
 * lf_online_chat_line_get_channel:
 * @self: a line
 *
 * Returns: the channel
 */
LfOnlineChatChannel
lf_online_chat_line_get_channel(LfOnlineChatLine *self);

/**
 * lf_online_chat_line_get_sender:
 * @self: a line
 *
 * Returns: (transfer none): the sender's display name, "" for the system
 */
const gchar *
lf_online_chat_line_get_sender(LfOnlineChatLine *self);

/**
 * lf_online_chat_line_get_target:
 * @self: a line
 *
 * Returns: (transfer none): the whisper's recipient or the channel, ""
 */
const gchar *
lf_online_chat_line_get_target(LfOnlineChatLine *self);

/**
 * lf_online_chat_line_get_text:
 * @self: a line
 *
 * Returns: (transfer none): the text
 */
const gchar *
lf_online_chat_line_get_text(LfOnlineChatLine *self);

/**
 * lf_online_chat_line_get_time:
 * @self: a line
 *
 * Returns: Unix seconds
 */
gint64
lf_online_chat_line_get_time(LfOnlineChatLine *self);

/**
 * lf_online_chat_line_get_entity:
 * @self: a line
 *
 * Returns: the sender's body (chat bubbles, name plates), 0 for none
 */
guint64
lf_online_chat_line_get_entity(LfOnlineChatLine *self);

/**
 * lf_online_chat_line_is_outgoing:
 * @self: a line
 *
 * Returns: %TRUE when this player sent it
 */
gboolean
lf_online_chat_line_is_outgoing(LfOnlineChatLine *self);

/**
 * lf_online_chat_line_is_hidden:
 * @self: a line
 *
 * Returns: %TRUE when a hook handler hid it (kept in the log, not shown)
 */
gboolean
lf_online_chat_line_is_hidden(LfOnlineChatLine *self);

/**
 * lf_online_chat_line_set_hidden:
 * @self: a line
 * @hidden: hide it from the chat window and the HUD
 */
void
lf_online_chat_line_set_hidden(
	LfOnlineChatLine *self,
	gboolean          hidden
);

/**
 * lf_online_chat_line_format:
 * @self: a line
 *
 * The line as the chat window shows it: "[Say] Wren: hello",
 * "To Dorn: hi", "Dorn whispers: hi", "[trade] Wren: ...", or the
 * system text alone.
 *
 * Returns: (transfer full): the text
 */
gchar *
lf_online_chat_line_format(LfOnlineChatLine *self);

/**
 * lf_online_chat_line_get_links:
 * @self: a line
 *
 * The gaps unit (G4): the item links the line carries, as the server
 * checked them: "state" a{sv} (the item's saved state) and "name" s
 * (the sender's name for it).  The text names link N as "[item:N]";
 * lf_online_chat_line_format() shows it as "[name]".
 *
 * Returns: (transfer none) (nullable): an aa{sv}, %NULL without links
 */
GVariant *
lf_online_chat_line_get_links(LfOnlineChatLine *self);

/**
 * lf_online_chat_line_set_links:
 * @self: a line
 * @links: (nullable): an aa{sv} of links (see
 *   lf_online_chat_line_get_links()), %NULL for none
 *
 * The gaps unit (G4): what a received line links.
 */
void
lf_online_chat_line_set_links(
	LfOnlineChatLine *self,
	GVariant         *links
);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfOnlineChatLine, lf_online_chat_line_unref)

/* ------------------------------------------------------------------ */
/* LfOnlineRosterEntry                                                */

/**
 * LfOnlineRosterEntry:
 *
 * A player on the roster, as the server described it to this player.
 * Reference-counted and immutable.
 */
typedef struct _LfOnlineRosterEntry LfOnlineRosterEntry;

#define LF_TYPE_ONLINE_ROSTER_ENTRY (lf_online_roster_entry_get_type())

GType lf_online_roster_entry_get_type(void) G_GNUC_CONST;

/**
 * lf_online_roster_entry_ref:
 * @self: an entry
 *
 * Returns: (transfer full): @self
 */
LfOnlineRosterEntry *
lf_online_roster_entry_ref(LfOnlineRosterEntry *self);

/**
 * lf_online_roster_entry_unref:
 * @self: (transfer full): an entry
 */
void
lf_online_roster_entry_unref(LfOnlineRosterEntry *self);

/**
 * lf_online_roster_entry_get_display_name:
 * @self: an entry
 *
 * Returns: (transfer none): the display name
 */
const gchar *
lf_online_roster_entry_get_display_name(LfOnlineRosterEntry *self);

/**
 * lf_online_roster_entry_get_room:
 * @self: an entry
 *
 * Returns: (transfer none): the room key, "" between rooms
 */
const gchar *
lf_online_roster_entry_get_room(LfOnlineRosterEntry *self);

/**
 * lf_online_roster_entry_get_guild_tag:
 * @self: an entry
 *
 * Returns: (transfer none): the guild tag (M20's slot), "" until then
 */
const gchar *
lf_online_roster_entry_get_guild_tag(LfOnlineRosterEntry *self);

/**
 * lf_online_roster_entry_get_entity:
 * @self: an entry
 *
 * Returns: the player's body, 0 between rooms
 */
guint64
lf_online_roster_entry_get_entity(LfOnlineRosterEntry *self);

/**
 * lf_online_roster_entry_get_role:
 * @self: an entry
 *
 * Returns: the role
 */
LfOnlineRole
lf_online_roster_entry_get_role(LfOnlineRosterEntry *self);

/**
 * lf_online_roster_entry_get_flags:
 * @self: an entry
 *
 * Returns: guest, friend, same room
 */
LfOnlineRosterFlags
lf_online_roster_entry_get_flags(LfOnlineRosterEntry *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfOnlineRosterEntry, lf_online_roster_entry_unref)

/* ------------------------------------------------------------------ */
/* LfOnlineFriend                                                     */

/**
 * LfOnlineFriend:
 *
 * An entry of the friend and ignore list.  Reference-counted and
 * immutable.
 */
typedef struct _LfOnlineFriend LfOnlineFriend;

#define LF_TYPE_ONLINE_FRIEND (lf_online_friend_get_type())

GType lf_online_friend_get_type(void) G_GNUC_CONST;

/**
 * lf_online_friend_ref:
 * @self: an entry
 *
 * Returns: (transfer full): @self
 */
LfOnlineFriend *
lf_online_friend_ref(LfOnlineFriend *self);

/**
 * lf_online_friend_unref:
 * @self: (transfer full): an entry
 */
void
lf_online_friend_unref(LfOnlineFriend *self);

/**
 * lf_online_friend_get_display_name:
 * @self: an entry
 *
 * Returns: (transfer none): the display name (the last one seen)
 */
const gchar *
lf_online_friend_get_display_name(LfOnlineFriend *self);

/**
 * lf_online_friend_get_state:
 * @self: an entry
 *
 * Returns: a request either way, a friend, or ignored
 */
LfOnlineFriendState
lf_online_friend_get_state(LfOnlineFriend *self);

/**
 * lf_online_friend_get_room:
 * @self: an entry
 *
 * Returns: (transfer none): a friend's room while online, else ""
 */
const gchar *
lf_online_friend_get_room(LfOnlineFriend *self);

/**
 * lf_online_friend_is_online:
 * @self: an entry
 *
 * Returns: %TRUE while a friend plays (requests and ignores: %FALSE)
 */
gboolean
lf_online_friend_is_online(LfOnlineFriend *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfOnlineFriend, lf_online_friend_unref)

/* ------------------------------------------------------------------ */
/* LfOnlinePresence                                                   */

#define LF_TYPE_ONLINE_PRESENCE (lf_online_presence_get_type())

G_DECLARE_FINAL_TYPE(LfOnlinePresence, lf_online_presence, LF, ONLINE_PRESENCE, GObject)

/**
 * lf_online_presence_get_lines:
 * @self: an #LfOnlinePresence
 *
 * Returns: (transfer container) (element-type LfOnlineChatLine): the
 *   chat log, oldest first
 */
GPtrArray *
lf_online_presence_get_lines(LfOnlinePresence *self);

/**
 * lf_online_presence_add_line:
 * @self: an #LfOnlinePresence
 * @line: a line (a notice, a local message)
 *
 * Adds a line to the log and emits #LfOnlinePresence::chat-line.
 */
void
lf_online_presence_add_line(
	LfOnlinePresence *self,
	LfOnlineChatLine *line
);

/**
 * lf_online_presence_add_system_line:
 * @self: an #LfOnlinePresence
 * @text: the text
 *
 * A %LF_ONLINE_CHAT_SYSTEM line now.
 */
void
lf_online_presence_add_system_line(
	LfOnlinePresence *self,
	const gchar      *text
);

/**
 * lf_online_presence_get_roster:
 * @self: an #LfOnlinePresence
 *
 * Returns: (transfer container) (element-type LfOnlineRosterEntry):
 *   every player online, this one too, by display name
 */
GPtrArray *
lf_online_presence_get_roster(LfOnlinePresence *self);

/**
 * lf_online_presence_find_entity:
 * @self: an #LfOnlinePresence
 * @entity: a body's entity id
 *
 * Returns: (transfer none) (nullable): the roster entry of that body
 */
LfOnlineRosterEntry *
lf_online_presence_find_entity(
	LfOnlinePresence *self,
	guint64           entity
);

/**
 * lf_online_presence_find_player:
 * @self: an #LfOnlinePresence
 * @display_name: a display name (any case)
 *
 * Returns: (transfer none) (nullable): the roster entry
 */
LfOnlineRosterEntry *
lf_online_presence_find_player(
	LfOnlinePresence *self,
	const gchar      *display_name
);

/**
 * lf_online_presence_get_friends:
 * @self: an #LfOnlinePresence
 *
 * Returns: (transfer container) (element-type LfOnlineFriend): friends,
 *   requests and ignored players, as the server listed them
 */
GPtrArray *
lf_online_presence_get_friends(LfOnlinePresence *self);

/**
 * lf_online_presence_get_channels:
 * @self: an #LfOnlinePresence
 *
 * Returns: (transfer full): the channels this player is in, sorted
 */
gchar **
lf_online_presence_get_channels(LfOnlinePresence *self);

/**
 * lf_online_presence_get_reply_target:
 * @self: an #LfOnlinePresence
 *
 * Returns: (transfer none) (nullable): who whispered last (/r)
 */
const gchar *
lf_online_presence_get_reply_target(LfOnlinePresence *self);

/**
 * lf_online_presence_is_muted:
 * @self: an #LfOnlinePresence
 *
 * Returns: %TRUE while the server says this player is muted
 */
gboolean
lf_online_presence_is_muted(LfOnlinePresence *self);

/**
 * lf_online_presence_set_channel:
 * @self: an #LfOnlinePresence
 * @channel: where lines without a command go (not whisper or system)
 * @name: (nullable): the channel's name for %LF_ONLINE_CHAT_CUSTOM
 */
void
lf_online_presence_set_channel(
	LfOnlinePresence    *self,
	LfOnlineChatChannel  channel,
	const gchar         *name
);

/**
 * lf_online_presence_get_channel:
 * @self: an #LfOnlinePresence
 * @name: (out) (optional) (transfer none): the custom channel's name
 *
 * Returns: where lines without a command go (say at first)
 */
LfOnlineChatChannel
lf_online_presence_get_channel(
	LfOnlinePresence  *self,
	const gchar      **name
);

/**
 * LfOnlineLinkResolver:
 * @name: the words a player wrote between brackets ("[Steel Longsword]")
 * @user_data: (closure): the data given to
 *   lf_online_presence_set_link_resolver()
 *
 * The gaps unit (G4): names an item the player carries for a chat link.
 *
 * Returns: (transfer full) (nullable): a link a{sv} ("state" a{sv},
 *   "name" s), %NULL when nothing carried is called that
 */
typedef GVariant *(*LfOnlineLinkResolver)(const gchar *name,
                                         gpointer     user_data);

/**
 * lf_online_presence_set_link_resolver:
 * @self: an #LfOnlinePresence
 * @resolver: (nullable) (scope notified) (closure user_data) (destroy notify): the resolver
 * @user_data: data for @resolver
 * @notify: (nullable): frees @user_data
 *
 * The gaps unit (G4): with a resolver, a chat line's "[words]" that name
 * a carried item travel as item links (at most
 * %LF_ONLINE_CHAT_MAX_LINKS a line); the online feature installs one
 * over the player's pack.
 */
void
lf_online_presence_set_link_resolver(
	LfOnlinePresence     *self,
	LfOnlineLinkResolver  resolver,
	gpointer              user_data,
	GDestroyNotify        notify
);

/**
 * lf_online_presence_send_chat_linked:
 * @self: an #LfOnlinePresence
 * @channel: the channel (not system)
 * @target: (nullable): the whisper's recipient or the custom channel
 * @text: the line, naming link N as "[item:N]"
 * @links: (transfer none): an aa{sv} of 1 .. %LF_ONLINE_CHAT_MAX_LINKS
 *   links ("state" a{sv}, "name" s)
 * @error: return location for a #GError
 *
 * The gaps unit (G4): a chat line with item links; the server checks
 * the items and that the text names each link.
 *
 * Returns: %TRUE when sent
 */
gboolean
lf_online_presence_send_chat_linked(
	LfOnlinePresence     *self,
	LfOnlineChatChannel   channel,
	const gchar          *target,
	const gchar          *text,
	GVariant             *links,
	GError              **error
);

/**
 * lf_online_presence_send_chat:
 * @self: an #LfOnlinePresence
 * @channel: the channel (not system)
 * @target: (nullable): the whisper's recipient or the custom channel
 * @text: the line
 * @error: return location for a #GError
 *
 * Returns: %TRUE when sent; %LF_ERROR_NOT_ALLOWED offline,
 *   %LF_ERROR_INVALID_DATA for an empty or unclean line or a missing
 *   target
 */
gboolean
lf_online_presence_send_chat(
	LfOnlinePresence     *self,
	LfOnlineChatChannel   channel,
	const gchar          *target,
	const gchar          *text,
	GError              **error
);

/**
 * lf_online_presence_send_emote:
 * @self: an #LfOnlinePresence
 * @emote: an emote
 * @target: (nullable): a display name
 * @error: return location for a #GError
 *
 * Returns: %TRUE when sent
 */
gboolean
lf_online_presence_send_emote(
	LfOnlinePresence  *self,
	LfOnlineEmote      emote,
	const gchar       *target,
	GError           **error
);

/**
 * lf_online_presence_send_roll:
 * @self: an #LfOnlinePresence
 * @low: the lowest result
 * @high: the highest result (at most 1000000)
 * @error: return location for a #GError
 *
 * The server rolls and tells the room.
 *
 * Returns: %TRUE when sent
 */
gboolean
lf_online_presence_send_roll(
	LfOnlinePresence  *self,
	guint              low,
	guint              high,
	GError           **error
);

/**
 * lf_online_presence_send_social:
 * @self: an #LfOnlinePresence
 * @action: the request
 * @target: (nullable): a display name or a channel
 * @text: (nullable): a report's reason
 * @error: return location for a #GError
 *
 * Returns: %TRUE when sent
 */
gboolean
lf_online_presence_send_social(
	LfOnlinePresence      *self,
	LfOnlineSocialAction   action,
	const gchar           *target,
	const gchar           *text,
	GError               **error
);

/**
 * lf_online_presence_send_moderate:
 * @self: an #LfOnlinePresence
 * @action: the staff command
 * @target: (nullable): a display name, an account id or a report number
 * @minutes: a mute's length
 * @text: (nullable): the reason, role or announcement
 * @error: return location for a #GError
 *
 * The server checks this player's role.
 *
 * Returns: %TRUE when sent
 */
gboolean
lf_online_presence_send_moderate(
	LfOnlinePresence   *self,
	LfOnlineModAction   action,
	const gchar        *target,
	guint               minutes,
	const gchar        *text,
	GError            **error
);

/**
 * lf_online_presence_set_appearance:
 * @self: an #LfOnlinePresence
 * @race: the character's race
 * @gender: its gender
 * @variant: the outfit 0 .. 3
 *
 * Sends how this player's body looks to others (when it changed, and
 * again after every log-in).
 */
void
lf_online_presence_set_appearance(
	LfOnlinePresence *self,
	LfRace            race,
	LfMobileGender    gender,
	guint             variant
);

/**
 * lf_online_presence_set_looks:
 * @self: an #LfOnlinePresence
 * @looks: (nullable): an "a(ss)" of the worn items' looks: an #LfEquipSlot
 *   nick and the appearance id drawn there per equipped slot (floating
 *   references are sunk); %NULL for none
 *
 * M21 integration (transmog): sends what this player's worn items look
 * like to the others (a looks message) when it changed, and again after
 * every log-in.  More than %LF_ONLINE_MAX_LOOKS entries or an entry the
 * wire refuses is dropped.
 */
void
lf_online_presence_set_looks(
	LfOnlinePresence *self,
	GVariant         *looks
);

/**
 * lf_online_presence_get_peer_looks:
 * @self: an #LfOnlinePresence
 * @entity: another player's body (its entity id)
 *
 * Returns: (transfer none) (nullable): that player's worn looks as the
 *   realm last sent them ("a(ss)"), %NULL when none came
 */
GVariant *
lf_online_presence_get_peer_looks(
	LfOnlinePresence *self,
	guint64           entity
);

/**
 * lf_online_presence_run_command:
 * @self: an #LfOnlinePresence
 * @command: a slash command without the slash, any case ("w", "wave")
 * @argument: (nullable): the rest of the line
 * @error: return location for a #GError
 *
 * The chat commands of docs/manual/chat.org: channels (s, say, y, yell,
 * w, whisper, tell, r, reply, p, party, g, realm, trade, c), join,
 * leave, the emotes, roll, friend, accept, unfriend, ignore, unignore,
 * who, report, and the staff's kick, mute, unmute, ban, unban, role,
 * announce, reports, closereport.  A command without text switches the
 * channel lines without a command go to.  Names with spaces are found
 * on the roster and the friend list, or quoted.
 *
 * Returns: %TRUE when handled; %FALSE with %LF_ERROR_NOT_FOUND for a
 *   command that is not a chat command (the caller may run it as a
 *   macro command), another error for bad use or offline
 */
gboolean
lf_online_presence_run_command(
	LfOnlinePresence  *self,
	const gchar       *command,
	const gchar       *argument,
	GError           **error
);

/**
 * lf_online_presence_is_command:
 * @command: a slash command without the slash
 *
 * Returns: %TRUE for a chat command of lf_online_presence_run_command()
 */
gboolean
lf_online_presence_is_command(const gchar *command);

/**
 * lf_online_presence_list_commands:
 *
 * Returns: (transfer full): every chat command, sorted
 */
gchar **
lf_online_presence_list_commands(void);

/**
 * lf_online_presence_execute:
 * @self: an #LfOnlinePresence
 * @line: a typed line: "/command argument" or text for the current
 *   channel
 * @error: return location for a #GError
 *
 * Returns: as lf_online_presence_run_command()
 */
gboolean
lf_online_presence_execute(
	LfOnlinePresence  *self,
	const gchar       *line,
	GError           **error
);

G_END_DECLS

#endif /* LF_ONLINE_PRESENCE_H */
