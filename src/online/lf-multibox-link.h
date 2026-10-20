/*
 * lf-multibox-link.h - the local key broadcast between one player's own
 *                      clients on one machine
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M16 unit U16.4.  Several librefall clients the same person started on
 * the same machine form a "broadcast group": the leader client listens
 * on a Unix domain socket in a private directory of the user's runtime
 * directory ($XDG_RUNTIME_DIR/librefall/multibox, mode 0700, the socket
 * 0600) and the other clients of the group connect to it.  Chosen input
 * actions pressed in the leader are sent to the members, which replay
 * them.  The link is strictly local and strictly the player's own:
 *
 *   - it is a Unix socket in a directory only the user can enter, never
 *     a TCP or UDP port, and nothing of it ever goes to the realm;
 *   - a peer proves it knows the per-machine secret (32 random bytes in
 *     the 0600 file `secret` of that directory, created on first use)
 *     with an HMAC-SHA256 challenge, and the leader proves it back, so
 *     neither side talks to a process that cannot read the user's files;
 *   - the leader also checks the connecting process's user id
 *     (SO_PEERCRED) against its own;
 *   - a directory or secret file that another user owns or that others
 *     can read is refused, never repaired silently.
 *
 * See docs/online/multiboxing.org ("The broadcast link").
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_MULTIBOX_LINK_H
#define LF_MULTIBOX_LINK_H

#include <glib-object.h>

#include "lf-types.h"

G_BEGIN_DECLS

/**
 * LF_MULTIBOX_GROUP_MAX:
 * The longest broadcast group name, in bytes.
 */
#define LF_MULTIBOX_GROUP_MAX (32)

/**
 * LF_MULTIBOX_MAX_PEERS:
 * The most members one leader takes.
 */
#define LF_MULTIBOX_MAX_PEERS (16)

/**
 * LF_MULTIBOX_LINE_MAX:
 * The longest line of the link's protocol, in bytes (the newline
 * included); a longer one drops the peer.
 */
#define LF_MULTIBOX_LINE_MAX (256)

/**
 * LF_MULTIBOX_HANDSHAKE_SECONDS:
 * How long a connecting peer has to authenticate.
 */
#define LF_MULTIBOX_HANDSHAKE_SECONDS (2)

/**
 * LfMultiboxRole:
 * @LF_MULTIBOX_ROLE_LEADER: listens and broadcasts (nick "leader")
 * @LF_MULTIBOX_ROLE_MEMBER: connects to the leader and replays (nick
 *   "member")
 *
 * A client's place in its broadcast group.
 */
typedef enum {
	LF_MULTIBOX_ROLE_LEADER,
	LF_MULTIBOX_ROLE_MEMBER
} LfMultiboxRole;

GType lf_multibox_role_get_type(void) G_GNUC_CONST;
#define LF_TYPE_MULTIBOX_ROLE (lf_multibox_role_get_type())

/**
 * lf_multibox_group_is_valid:
 * @group: (nullable): a candidate group name
 *
 * A group name is 1 .. %LF_MULTIBOX_GROUP_MAX ASCII letters, digits, `-`
 * and `_`, starting with a letter or a digit (a safe file name).
 *
 * Returns: %TRUE when @group is valid
 */
gboolean
lf_multibox_group_is_valid(const gchar *group);

/**
 * lf_multibox_action_is_valid:
 * @action: (nullable): an input action name
 *
 * Returns: %TRUE for 1 .. 64 characters of lower-case ASCII letters,
 *   digits and `-` (the shape of every input action)
 */
gboolean
lf_multibox_action_is_valid(const gchar *action);

/**
 * lf_multibox_get_directory:
 * @runtime_dir: (nullable): the base directory, %NULL for
 *   g_get_user_runtime_dir()
 *
 * Returns: (transfer full): `librefall/multibox` in @runtime_dir: where
 *   the sockets and the secret live
 */
gchar *
lf_multibox_get_directory(const gchar *runtime_dir);

/**
 * lf_multibox_ensure_directory:
 * @directory: a directory from lf_multibox_get_directory()
 * @error: return location for a #GError
 *
 * Creates @directory with mode 0700 when it is missing and checks it: a
 * directory (not a link) owned by the user, without any permission for
 * the group or others.
 *
 * Returns: %TRUE when it is private; %FALSE with %LF_ERROR_NOT_ALLOWED
 *   naming what is wrong, %LF_ERROR_IO when it cannot be made
 */
gboolean
lf_multibox_ensure_directory(
	const gchar  *directory,
	GError      **error
);

/**
 * lf_multibox_load_secret:
 * @directory: a private directory (lf_multibox_ensure_directory())
 * @error: return location for a #GError
 *
 * The per-machine secret: the file `secret` of @directory, created with
 * mode 0600 and 32 random bytes (hex) when it is missing.  An existing
 * file must be a regular file of the user's, unreadable to others.
 *
 * Returns: (transfer full) (nullable): the 32 secret bytes; %NULL with
 *   %LF_ERROR_NOT_ALLOWED for an unsafe file, %LF_ERROR_INVALID_DATA for
 *   a damaged one, %LF_ERROR_IO when it cannot be read or written
 */
GBytes *
lf_multibox_load_secret(
	const gchar  *directory,
	GError      **error
);

#define LF_TYPE_MULTIBOX_LINK (lf_multibox_link_get_type())
G_DECLARE_FINAL_TYPE(LfMultiboxLink, lf_multibox_link, LF, MULTIBOX_LINK, GObject)

/**
 * lf_multibox_link_new:
 * @role: leader or member
 * @group: the broadcast group (lf_multibox_group_is_valid())
 * @profile: (nullable): the client's M8 profile (the leader lists its
 *   members by it), %NULL for the active one
 * @runtime_dir: (nullable): the base directory, %NULL for the user's
 *   runtime directory (tests give a temporary one)
 * @error: return location for a #GError
 *
 * Opens the link: the private directory and the secret first; a leader
 * then binds `<group>.sock` (a stale socket of a leader that died is
 * replaced), a member connects to it from lf_multibox_link_iterate()
 * (and again, every second, while the leader is not there).
 *
 * Returns: (transfer full) (nullable): the link; %NULL with
 *   %LF_ERROR_INVALID_DATA for a bad group, the errors of
 *   lf_multibox_ensure_directory() and lf_multibox_load_secret(),
 *   %LF_ERROR_NOT_ALLOWED when the group has a leader already, %LF_ERROR_IO
 *   when the socket cannot be made
 */
LfMultiboxLink *
lf_multibox_link_new(
	LfMultiboxRole   role,
	const gchar     *group,
	const gchar     *profile,
	const gchar     *runtime_dir,
	GError         **error
);

/**
 * lf_multibox_link_get_role:
 * @self: an #LfMultiboxLink
 *
 * Returns: the role
 */
LfMultiboxRole
lf_multibox_link_get_role(LfMultiboxLink *self);

/**
 * lf_multibox_link_get_group:
 * @self: an #LfMultiboxLink
 *
 * Returns: (transfer none): the group
 */
const gchar *
lf_multibox_link_get_group(LfMultiboxLink *self);

/**
 * lf_multibox_link_get_socket_path:
 * @self: an #LfMultiboxLink
 *
 * Returns: (transfer none): the group's socket
 */
const gchar *
lf_multibox_link_get_socket_path(LfMultiboxLink *self);

/**
 * lf_multibox_link_iterate:
 * @self: an #LfMultiboxLink
 *
 * Never blocks: a leader accepts and authenticates members and drops the
 * ones that fail, time out or break the protocol; a member connects,
 * authenticates and emits #LfMultiboxLink::action for every action the
 * leader sent.  The game calls it every frame.
 */
void
lf_multibox_link_iterate(LfMultiboxLink *self);

/**
 * lf_multibox_link_broadcast:
 * @self: a leader's #LfMultiboxLink
 * @action: an input action (lf_multibox_action_is_valid())
 *
 * Sends @action to every authenticated member.
 *
 * Returns: the members it was sent to (0 for a member's link or a bad
 *   action)
 */
guint
lf_multibox_link_broadcast(
	LfMultiboxLink *self,
	const gchar    *action
);

/**
 * lf_multibox_link_broadcast_hold:
 * @self: a leader's #LfMultiboxLink
 * @action: an input action (lf_multibox_action_is_valid())
 * @down: held down, or let go
 *
 * The gaps unit (M16 sent presses only): a key the leader holds (a
 * movement key) and when it lets go, so members move as long as it does;
 * members emit #LfMultiboxLink::hold.  The leader repeats a held key's
 * "hold" now and then (#LfMultibox): a member lets go of a key it has not
 * heard about for a while.
 *
 * Returns: the members it was sent to
 */
guint
lf_multibox_link_broadcast_hold(
	LfMultiboxLink *self,
	const gchar    *action,
	gboolean        down
);

/**
 * lf_multibox_link_send_hold:
 * @self: an #LfMultiboxLink
 * @action: an input action (lf_multibox_action_is_valid())
 * @down: held down, or let go
 * @everyone: %FALSE lets round robin (lf_multibox_link_set_round_robin())
 *   send it to one box in turn
 *
 * M22 (U22.3): a held key of the broadcast source, whichever client that
 * is.  A leader sends it to its members (as
 * lf_multibox_link_broadcast_hold()); a member that is the source (the
 * main box of a `--multibox` launch) sends it up, and the leader replays
 * it itself (#LfMultiboxLink::hold) and relays it to the other members.
 * With round robin a key goes to one box in turn, and its repeats and
 * its release follow it there.
 *
 * Returns: the boxes it went to (a member: 1 when sent up)
 */
guint
lf_multibox_link_send_hold(
	LfMultiboxLink *self,
	const gchar    *action,
	gboolean        down,
	gboolean        everyone
);

/**
 * lf_multibox_link_set_round_robin:
 * @self: an #LfMultiboxLink
 * @on: a leader sends each held key that may rotate to one box in turn
 *
 * M22 (U22.3).  Only the leader's setting counts.
 */
void
lf_multibox_link_set_round_robin(
	LfMultiboxLink *self,
	gboolean        on
);

/**
 * lf_multibox_link_get_round_robin:
 * @self: an #LfMultiboxLink
 *
 * Returns: whether round robin is on
 */
gboolean
lf_multibox_link_get_round_robin(LfMultiboxLink *self);

/**
 * lf_multibox_link_set_name:
 * @self: an #LfMultiboxLink
 * @name: (nullable): the client's display name on the realm, %NULL when
 *   offline
 *
 * A member tells its leader (now and after every reconnection) who it
 * plays as, so `/multibox invite` can invite it.
 */
void
lf_multibox_link_set_name(
	LfMultiboxLink *self,
	const gchar    *name
);

/**
 * lf_multibox_link_is_connected:
 * @self: an #LfMultiboxLink
 *
 * Returns: a member: %TRUE once authenticated to its leader (both ways);
 *   a leader: %TRUE while it listens
 */
gboolean
lf_multibox_link_is_connected(LfMultiboxLink *self);

/**
 * lf_multibox_link_get_peer_count:
 * @self: an #LfMultiboxLink
 *
 * Returns: a leader's authenticated members (0 for a member)
 */
guint
lf_multibox_link_get_peer_count(LfMultiboxLink *self);

/**
 * lf_multibox_link_list_peers:
 * @self: an #LfMultiboxLink
 *
 * Returns: (transfer full): a leader's authenticated members as
 *   "profile" or "profile=display name", in the order they joined
 */
gchar **
lf_multibox_link_list_peers(LfMultiboxLink *self);

/**
 * lf_multibox_link_list_peer_names:
 * @self: an #LfMultiboxLink
 *
 * Returns: (transfer full): the display names the leader's members
 *   reported (members offline on the realm are left out)
 */
gchar **
lf_multibox_link_list_peer_names(LfMultiboxLink *self);

/**
 * lf_multibox_link_get_refused_count:
 * @self: an #LfMultiboxLink
 *
 * Returns: peers refused since the link opened: a failed proof, another
 *   user, a timeout, a protocol error, a full group (a member counts a
 *   leader that failed its proof)
 */
guint
lf_multibox_link_get_refused_count(LfMultiboxLink *self);

/**
 * lf_multibox_link_get_last_refusal:
 * @self: an #LfMultiboxLink
 *
 * Returns: (transfer none) (nullable): why the last peer was refused
 */
const gchar *
lf_multibox_link_get_last_refusal(LfMultiboxLink *self);

/**
 * LfMultiboxLink::action:
 * @link: the member's #LfMultiboxLink
 * @action: the input action the leader pressed
 *
 * The leader broadcast @action (members only; validated).
 */

/**
 * LfMultiboxLink::hold:
 * @link: the member's #LfMultiboxLink
 * @action: the input action
 * @down: held down, or let go
 *
 * The leader holds @action down or let go of it (members only;
 * validated; the gaps unit).
 */

/**
 * LfMultiboxLink::peers-changed:
 * @link: the #LfMultiboxLink
 *
 * A member joined or left (the leader), or the link to the leader came
 * up or went down (a member).
 */

G_END_DECLS

#endif /* LF_MULTIBOX_LINK_H */
