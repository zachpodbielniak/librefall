/*
 * lf-server-social.h - the realm's presence: chat routing, emotes, dice,
 * the roster, friends and ignores, channels, reports and moderation
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M16 unit U16.2.  Owned by #LfServer, on its main context: the server
 * hands it the presence messages of logged-in players (opcodes 7 .. 12),
 * tells it who joins and leaves, and runs it every pass.  Everything is
 * decided here, never by a client: who hears a line (the room and the
 * distance for say, the room for yell, one player for a whisper, the
 * party through a resolver U16.3 installs, the members of a channel),
 * the rate and length limits, mutes and ignores, the dice, the
 * friendships (both sides, in the store), the staff's rights.  See
 * docs/online/presence.org and docs/online/moderation.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_SERVER_SOCIAL_H
#define LF_SERVER_SOCIAL_H

#include <glib-object.h>

#include "lf-types.h"
#include "online/lf-online-protocol.h"
#include "online/lf-online-social.h"

G_BEGIN_DECLS

/* the server is declared in lf-server.h, which includes this header */
typedef struct _LfServer LfServer;

/**
 * LF_SERVER_SOCIAL_CONSOLE:
 * The actor name of the server console's staff commands (an admin).
 */
#define LF_SERVER_SOCIAL_CONSOLE "console"

/**
 * LF_SERVER_SOCIAL_EMOTE_SECONDS:
 * How long an emote's pose stays in the player body's flags.
 */
#define LF_SERVER_SOCIAL_EMOTE_SECONDS (4)

#define LF_TYPE_SERVER_SOCIAL (lf_server_social_get_type())

G_DECLARE_FINAL_TYPE(LfServerSocial, lf_server_social, LF, SERVER_SOCIAL, GObject)

/**
 * LfServerPartyFunc:
 * @social: the realm's presence
 * @account: a logged-in account
 * @slot: (out): the party's colour slot (1 .. 255) for name plates
 * @user_data: (closure): the data given to lf_server_social_set_party_func()
 *
 * Who is in @account's party (U16.3's groups install one).
 *
 * Returns: (transfer full) (nullable) (array zero-terminated=1): the
 *   party's accounts (with @account), %NULL when not in a party
 */
typedef gchar **(*LfServerPartyFunc)(LfServerSocial *social,
                                     const gchar    *account,
                                     guint          *slot,
                                     gpointer        user_data);

/**
 * lf_server_social_new:
 * @server: the server (borrowed: it owns the social service)
 *
 * Returns: (transfer full): the service (lf_server_new() makes it)
 */
LfServerSocial *
lf_server_social_new(LfServer *server);

/**
 * lf_server_social_player_joined:
 * @self: an #LfServerSocial
 * @account: an account that was just welcomed
 *
 * Loads its friends, ignores, channels and mute from the store (guests
 * keep them in memory only), sends it the roster and its friend list,
 * tells the others and its online friends.
 */
void
lf_server_social_player_joined(
	LfServerSocial *self,
	const gchar    *account
);

/**
 * lf_server_social_player_left:
 * @self: an #LfServerSocial
 * @account: an account that logged out
 *
 * Tells the others and its online friends; forgets it.
 */
void
lf_server_social_player_left(
	LfServerSocial *self,
	const gchar    *account
);

/**
 * lf_server_social_handles:
 * @opcode: a client opcode
 *
 * Returns: %TRUE for the presence messages this service takes
 */
gboolean
lf_server_social_handles(guint opcode);

/**
 * lf_server_social_handle:
 * @self: an #LfServerSocial
 * @account: the logged-in sender
 * @opcode: a presence opcode (lf_server_social_handles())
 * @payload: its validated payload
 *
 * Acts on one message (after the realm's sequence and rate checks).
 * Refusals go back to the sender as notices or "refused" events; the
 * connection stays.
 */
void
lf_server_social_handle(
	LfServerSocial *self,
	const gchar    *account,
	guint           opcode,
	GVariant       *payload
);

/**
 * lf_server_social_iterate:
 * @self: an #LfServerSocial
 * @now_us: the monotonic time
 *
 * Ends poses and mutes that ran out, sends roster changes (rooms), and
 * refreshes party slots.  The server calls it every pass.
 */
void
lf_server_social_iterate(
	LfServerSocial *self,
	gint64          now_us
);

/**
 * lf_server_social_speak:
 * @self: an #LfServerSocial
 * @account: the speaking account: a player the server runs itself (a
 *   bot, lf_server_add_bot()), who has no connection of its own
 * @display: its display name
 * @channel: %LF_ONLINE_CHAT_SAY (the room within `say-distance` of the
 *   speaker) or %LF_ONLINE_CHAT_PARTY (its party; refused without one)
 * @text: the line (one line of clean text)
 *
 * The gaps unit (M17 left the server bots' lines on a signal only): a
 * line spoken by a player without a connection reaches the players who
 * would hear it as a chat line of @channel, through the server mods'
 * chat filter (a block or a bad rewrite drops it) and the listeners'
 * ignores, and counts as routed (#LfServerSocial::chat-routed).
 *
 * Returns: how many players it reached
 */
guint
lf_server_social_speak(
	LfServerSocial      *self,
	const gchar         *account,
	const gchar         *display,
	LfOnlineChatChannel  channel,
	const gchar         *text
);

/**
 * lf_server_social_set_party_func:
 * @self: an #LfServerSocial
 * @func: (scope notified) (closure user_data) (destroy destroy) (nullable):
 *   the resolver, %NULL to remove it
 * @user_data: data for @func
 * @destroy: (nullable): frees @user_data
 *
 * The party slot: who hears party chat and which colour a name plate
 * gets.  Without a resolver party chat is refused ("not in a party").
 */
void
lf_server_social_set_party_func(
	LfServerSocial    *self,
	LfServerPartyFunc  func,
	gpointer           user_data,
	GDestroyNotify     destroy
);

/**
 * lf_server_social_moderate:
 * @self: an #LfServerSocial
 * @actor: the staff member's account, or %LF_SERVER_SOCIAL_CONSOLE
 * @action: the command
 * @target: a display name of a player online or an account id (UNBAN:
 *   an account id; CLOSE_REPORT: a number; ANNOUNCE, REPORTS: "")
 * @minutes: MUTE: how long (0: ten minutes)
 * @text: the reason, the role's nick (ROLE) or the announcement
 * @reply: (out) (transfer full) (optional): what the actor is told
 * @error: return location for a #GError
 *
 * The staff commands, with the actor's role checked: moderators kick,
 * mute, unmute, announce and read and close reports; admins also ban,
 * unban and give roles.  Nobody acts on themselves or on staff of their
 * own rank or higher.
 *
 * Returns: %TRUE when done; %LF_ERROR_NOT_ALLOWED without the rights,
 *   %LF_ERROR_NOT_FOUND for an unknown target, %LF_ERROR_INVALID_DATA
 *   for bad arguments
 */
gboolean
lf_server_social_moderate(
	LfServerSocial     *self,
	const gchar        *actor,
	LfOnlineModAction   action,
	const gchar        *target,
	guint               minutes,
	const gchar        *text,
	gchar             **reply,
	GError            **error
);

/**
 * lf_server_social_console_handles:
 * @line: one console line
 *
 * Whether @line's first word is one of the staff's console commands
 * lf_server_social_console() runs (`who`, `kick`, `mute`, `unmute`,
 * `ban`, `unban`, `role`, `announce`, `reports`, `report`, `close`,
 * `help`); librefall-server hands every other line to the server mods.
 *
 * Returns: %TRUE for a staff command
 */
gboolean
lf_server_social_console_handles(const gchar *line);

/**
 * lf_server_social_console:
 * @self: an #LfServerSocial
 * @line: one console line ("kick Wren spamming", "help")
 *
 * The server console: `who`, `kick`, `mute`, `unmute`, `ban`, `unban`,
 * `role`, `announce`, `reports`, `report`, `close`, `help`.  Names with
 * spaces are quoted.  The console acts as an admin.
 *
 * Returns: (transfer full): the answer to print
 */
gchar *
lf_server_social_console(
	LfServerSocial *self,
	const gchar    *line
);

/**
 * lf_server_social_get_mute:
 * @self: an #LfServerSocial
 * @account: an account online
 * @reason: (out) (optional) (transfer none): why
 *
 * Returns: the Unix time the account's mute ends, 0 when not muted
 */
gint64
lf_server_social_get_mute(
	LfServerSocial  *self,
	const gchar     *account,
	const gchar    **reason
);

/**
 * lf_server_social_get_dropped:
 * @self: an #LfServerSocial
 *
 * Returns: chat lines, emotes and requests dropped by the rate and
 *   length limits since the start
 */
guint64
lf_server_social_get_dropped(LfServerSocial *self);

/**
 * lf_server_social_refresh_player:
 * @self: an #LfServerSocial
 * @account: a playing account
 *
 * The gaps unit (G4): sends the account's roster entry again to every
 * player and itself (a changed guild title for the name plates).
 */
void
lf_server_social_refresh_player(
	LfServerSocial *self,
	const gchar    *account
);

G_END_DECLS

#endif /* LF_SERVER_SOCIAL_H */
