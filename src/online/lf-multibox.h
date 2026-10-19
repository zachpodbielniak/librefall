/*
 * lf-multibox.h - multiboxing: several of the player's own clients on
 *                 one machine, /follow, /assist, /target and the key
 *                 broadcast
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M16 unit U16.4.  Each client is its own M8 profile (`--profile NAME`:
 * its own configuration, key bindings, saves and account), on its own
 * realm account (one seat per account); `librefall --multibox N` starts
 * N of them side by side (lf_multibox_plan_launch()).  In a session of
 * the online feature an #LfMultibox (object data of the session) adds:
 *
 *   - `/follow [name]`: the player walks after a member of its group
 *     (the #LfAgent, toward the member's replicated position) until the
 *     player presses a key of its own, the member leaves the room or gets
 *     too far; `/stopfollow`;
 *   - `/assist [name]`: target what the member targets (members tell
 *     their group what they target with %LF_ONLINE_OPCODE_TARGET);
 *   - `/target name`: a member (the party target) before a foe;
 *   - the macro conditions of the group ([party], [group:raid], [leader],
 *     [follow], [member], [@name]) through lf_macro_runner_set_units();
 *   - `/multibox`: the broadcast link's state, `on` / `off`, `invite`
 *     (invites every client of the broadcast group);
 *   - the key broadcast (#LfMultiboxLink): the leader client sends the
 *     chosen actions it presses (multibox.actions) to the other clients
 *     of its broadcast group, which replay them with lf_input_trigger().
 *     Only the player's own clients on this machine take part; nothing of
 *     it goes over the network.
 *
 * See docs/online/multiboxing.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_MULTIBOX_H
#define LF_MULTIBOX_H

#include <glib-object.h>

#include "lf-types.h"
#include "session/lf-session.h"
#include "online/lf-online-client.h"
#include "online/lf-online-party.h"
#include "online/lf-multibox-link.h"
#include "game/lf-input.h"

G_BEGIN_DECLS

/**
 * LF_MULTIBOX_SLASH_OWNER:
 * The owner tag of the slash commands an #LfMultibox registers.
 */
#define LF_MULTIBOX_SLASH_OWNER "multibox"

/**
 * LF_MULTIBOX_MAX_CLIENTS:
 * The most clients `--multibox` starts.
 */
#define LF_MULTIBOX_MAX_CLIENTS (10)

/**
 * LF_MULTIBOX_FOLLOW_RANGE:
 * Metres beyond which a followed member is lost.
 */
#define LF_MULTIBOX_FOLLOW_RANGE (100.0)

/**
 * LF_MULTIBOX_LOST_SECONDS:
 * How long a followed member may be out of sight (another room, no
 * position) before `/follow` stops.
 */
#define LF_MULTIBOX_LOST_SECONDS (5.0)

/**
 * LF_MULTIBOX_ASSIST_RADIUS:
 * Metres around a member's reported target within which `/assist` looks
 * for the foe of that name in the player's own world.
 */
#define LF_MULTIBOX_ASSIST_RADIUS (8.0)

/**
 * LF_MULTIBOX_TARGET_NAME_MAX:
 * The longest target name a %LF_ONLINE_OPCODE_TARGET carries, in bytes.
 */
#define LF_MULTIBOX_TARGET_NAME_MAX (64)

/**
 * LfMultiboxTargetKind:
 * @LF_MULTIBOX_TARGET_NONE: nothing targeted (nick "none")
 * @LF_MULTIBOX_TARGET_FOE: a creature or a person of the member's world,
 *   by name and position (nick "foe")
 * @LF_MULTIBOX_TARGET_MEMBER: a member of the group, by account (nick
 *   "member")
 *
 * What a member targets, as %LF_ONLINE_OPCODE_TARGET tells its group.
 */
typedef enum {
	LF_MULTIBOX_TARGET_NONE,
	LF_MULTIBOX_TARGET_FOE,
	LF_MULTIBOX_TARGET_MEMBER
} LfMultiboxTargetKind;

GType lf_multibox_target_kind_get_type(void) G_GNUC_CONST;
#define LF_TYPE_MULTIBOX_TARGET_KIND (lf_multibox_target_kind_get_type())

/**
 * LfMultiboxSource:
 * @LF_MULTIBOX_SOURCE_LEADER: the broadcast group's leader sends its
 *   presses (M16; nick "leader")
 * @LF_MULTIBOX_SOURCE_THIS: this client sends (the main box of a
 *   `--multibox` launch, whichever that is; nick "this")
 * @LF_MULTIBOX_SOURCE_OTHER: another client sends (nick "other")
 *
 * M22 (U22.3): whose presses the key broadcast sends.  A member that is
 * the source sends its keys up the link; the leader replays and relays
 * them (lf_multibox_link_send_hold()).
 */
typedef enum {
	LF_MULTIBOX_SOURCE_LEADER,
	LF_MULTIBOX_SOURCE_THIS,
	LF_MULTIBOX_SOURCE_OTHER
} LfMultiboxSource;

GType lf_multibox_source_get_type(void) G_GNUC_CONST;
#define LF_TYPE_MULTIBOX_SOURCE (lf_multibox_source_get_type())

/* ------------------------------------------------------------------ */
/* The wire and the launcher                                          */

/**
 * lf_multibox_validate_payload:
 * @opcode: %LF_ONLINE_OPCODE_TARGET or %LF_ONLINE_OPCODE_MEMBER_TARGET
 * @payload: a payload already checked for the opcode's type
 *
 * The content checks of the target messages (used by
 * lf_online_validate()): a known kind, names and accounts in UTF-8
 * within their limits, a well-formed room key, finite coordinates, and
 * nothing named for %LF_MULTIBOX_TARGET_NONE.
 *
 * Returns: %TRUE when the payload is acceptable
 */
gboolean
lf_multibox_validate_payload(
	guint     opcode,
	GVariant *payload
);

/**
 * lf_multibox_profile_name:
 * @base: a profile name prefix (lf_profile_name_is_valid())
 * @index: the client, from 1
 *
 * Returns: (transfer full): "@base-@index" ("box-2")
 */
gchar *
lf_multibox_profile_name(
	const gchar *base,
	guint        index
);

/**
 * lf_multibox_plan_launch:
 * @count: clients, 2 .. %LF_MULTIBOX_MAX_CLIENTS
 * @base: (nullable): the profiles' prefix, %NULL for "box"
 * @program: the librefall executable to run
 * @width: each window's width
 * @height: each window's height
 * @extra: (array zero-terminated=1) (nullable): more arguments for every
 *   client (`--arena2 DIR`, `--set ...`)
 * @error: return location for a #GError
 *
 * The command lines of a multibox launch: client i runs `--profile
 * BASE-i` in its own window of @width x @height, tiled left to right and
 * top to bottom, all in broadcast group BASE, client 1 its leader:
 * `--set multibox.broadcast=true --set multibox.group=BASE --set
 * multibox.leader=true|false --set multibox.window-x=X --set
 * multibox.window-y=Y --set video.width=W --set video.height=H`, then
 * @extra.  Nothing is started.
 *
 * Returns: (transfer full) (element-type GStrv) (nullable): one argument
 *   vector per client; %NULL with %LF_ERROR_INVALID_DATA for a bad count,
 *   base or size
 */
GPtrArray *
lf_multibox_plan_launch(
	guint                count,
	const gchar         *base,
	const gchar         *program,
	gint                 width,
	gint                 height,
	const gchar * const *extra,
	GError             **error
);

/**
 * lf_multibox_prepare_profiles:
 * @count: clients
 * @base: (nullable): the profiles' prefix, %NULL for "box"
 * @error: return location for a #GError
 *
 * Creates the profiles a launch of @count clients uses that do not exist
 * yet (existing ones are left as they are).
 *
 * Returns: %TRUE on success; the errors of lf_profile_create()
 */
gboolean
lf_multibox_prepare_profiles(
	guint         count,
	const gchar  *base,
	GError      **error
);

/* ------------------------------------------------------------------ */
/* LfMultibox                                                         */

#define LF_TYPE_MULTIBOX (lf_multibox_get_type())
G_DECLARE_FINAL_TYPE(LfMultibox, lf_multibox, LF, MULTIBOX, GObject)

/**
 * lf_multibox_attach:
 * @session: a session
 * @client: the online feature's client
 *
 * The session's multiboxing, made once (object data of @session): the
 * slash commands and the group's macro conditions on the session's macro
 * runner, the input hook that stops `/follow`, the client's target
 * messages.  A session already attached to another client is moved to
 * @client.
 *
 * Returns: (transfer none): the session's #LfMultibox
 */
LfMultibox *
lf_multibox_attach(
	LfSession      *session,
	LfOnlineClient *client
);

/**
 * lf_multibox_get_for_session:
 * @session: a session
 *
 * Returns: (transfer none) (nullable): what lf_multibox_attach() made
 */
LfMultibox *
lf_multibox_get_for_session(LfSession *session);

/**
 * lf_multibox_get_client:
 * @self: an #LfMultibox
 *
 * Returns: (transfer none) (nullable): the client
 */
LfOnlineClient *
lf_multibox_get_client(LfMultibox *self);

/**
 * lf_multibox_update:
 * @self: an #LfMultibox
 * @delta: seconds of this frame
 *
 * One frame: the broadcast link, the follow step (a new walk goal when
 * the member moved), the player's target to its group when it changed.
 * The online feature calls it after the client's iteration.
 */
void
lf_multibox_update(
	LfMultibox *self,
	gdouble     delta
);

/**
 * lf_multibox_set_input:
 * @self: an #LfMultibox
 * @input: (nullable): the game's input map, where broadcast actions are
 *   replayed
 */
void
lf_multibox_set_input(
	LfMultibox *self,
	LfInput    *input
);

/**
 * lf_multibox_set_follow_distance:
 * @self: an #LfMultibox
 * @metres: how close `/follow` stays behind the member, 1 .. 20
 */
void
lf_multibox_set_follow_distance(
	LfMultibox *self,
	gdouble     metres
);

/**
 * lf_multibox_find_member:
 * @self: an #LfMultibox
 * @name: (nullable): a member's display name or account (case does not
 *   matter), "partyN" (the Nth other member), %NULL or "" for the party
 *   target
 *
 * Returns: (transfer none) (nullable): the member
 */
LfPartyMember *
lf_multibox_find_member(
	LfMultibox  *self,
	const gchar *name
);

/* --- /follow --- */

/**
 * lf_multibox_follow:
 * @self: an #LfMultibox
 * @name: (nullable): a member (lf_multibox_find_member()), %NULL for the
 *   party target
 * @error: return location for a #GError
 *
 * Starts following a member of the player's group: every frame the
 * agent walks (or runs, far behind) toward the member's replicated
 * position until within the follow distance.  It stops on an input
 * action of the player's own (not one replayed from the broadcast), when
 * the member leaves the group, is out of sight for
 * %LF_MULTIBOX_LOST_SECONDS, or gets farther than
 * %LF_MULTIBOX_FOLLOW_RANGE.
 *
 * Returns: %TRUE when following; %FALSE with %LF_ERROR_NOT_ALLOWED when
 *   not online or in no group, %LF_ERROR_NOT_FOUND for no such member,
 *   %LF_ERROR_INVALID_DATA for the player itself
 */
gboolean
lf_multibox_follow(
	LfMultibox   *self,
	const gchar  *name,
	GError      **error
);

/**
 * lf_multibox_stop_follow:
 * @self: an #LfMultibox
 * @reason: (nullable): why ("input", "stopped", "lost", "left")
 *
 * Stops following (and the agent's walk); a no-op when not following.
 */
void
lf_multibox_stop_follow(
	LfMultibox  *self,
	const gchar *reason
);

/**
 * lf_multibox_get_following:
 * @self: an #LfMultibox
 *
 * Returns: (transfer none) (nullable): the account followed
 */
const gchar *
lf_multibox_get_following(LfMultibox *self);

/**
 * lf_multibox_get_stop_reason:
 * @self: an #LfMultibox
 *
 * Returns: (transfer none) (nullable): why the last follow stopped
 */
const gchar *
lf_multibox_get_stop_reason(LfMultibox *self);

/* --- /assist and /target --- */

/**
 * lf_multibox_get_member_target:
 * @self: an #LfMultibox
 * @account: a member's account
 * @kind: (out) (optional): what it targets
 * @name: (out) (optional) (transfer none): a foe's name
 * @target_account: (out) (optional) (transfer none): a member's account
 * @room: (out) (optional) (transfer none): the room the member is in
 * @position: (out caller-allocates) (optional) (array fixed-size=3): a
 *   foe's position in the room's frame
 *
 * What a member last told its group it targets.
 *
 * Returns: %TRUE when the member told something
 */
gboolean
lf_multibox_get_member_target(
	LfMultibox            *self,
	const gchar           *account,
	LfMultiboxTargetKind  *kind,
	const gchar          **name,
	const gchar          **target_account,
	const gchar          **room,
	gdouble               *position
);

/**
 * lf_multibox_assist:
 * @self: an #LfMultibox
 * @name: (nullable): a member, %NULL for the party target
 * @error: return location for a #GError
 *
 * `/assist`: targets what the member targets: another member (the party
 * target), or the living foe of that name nearest to where the member
 * sees it (within %LF_MULTIBOX_ASSIST_RADIUS; each client runs its own
 * foes until server-run rooms), else the nearest of that name within the
 * macro target range.
 *
 * Returns: %TRUE when a target was set; %FALSE with %LF_ERROR_NOT_ALLOWED
 *   offline or in no group, %LF_ERROR_NOT_FOUND for no such member, a
 *   member without a target, or a foe not found here
 */
gboolean
lf_multibox_assist(
	LfMultibox   *self,
	const gchar  *name,
	GError      **error
);

/**
 * lf_multibox_target:
 * @self: an #LfMultibox
 * @name: a member, or a creature's or a person's name
 * @error: return location for a #GError
 *
 * `/target name`: a member of the group becomes the party target;
 * otherwise the nearest living entity whose name contains @name becomes
 * the macro target.
 *
 * Returns: %TRUE when something was targeted; %FALSE with
 *   %LF_ERROR_NOT_FOUND
 */
gboolean
lf_multibox_target(
	LfMultibox   *self,
	const gchar  *name,
	GError      **error
);

/* --- the broadcast --- */

/**
 * lf_multibox_set_link:
 * @self: an #LfMultibox
 * @link: (nullable): the client's broadcast link (the online feature's,
 *   with multibox.broadcast)
 *
 * A leader's link sends the player's presses of the broadcast actions; a
 * member's replays what its leader sends into the input map.
 */
void
lf_multibox_set_link(
	LfMultibox     *self,
	LfMultiboxLink *link
);

/**
 * lf_multibox_get_link:
 * @self: an #LfMultibox
 *
 * Returns: (transfer none) (nullable): the broadcast link
 */
LfMultiboxLink *
lf_multibox_get_link(LfMultibox *self);

/**
 * lf_multibox_set_broadcast_actions:
 * @self: an #LfMultibox
 * @patterns: (nullable): comma separated action names or simple patterns
 *   ("action-bar-1-*,jump"; multibox.actions), %NULL or "" for none
 *
 * The actions the leader sends and a member replays (both check).  The
 * actions that would act on the client rather than the character are
 * never broadcast whatever the list says: the console, quicksave,
 * quickload, pause, screenshot, the key bindings and macros windows, the
 * user interface's clicks, and this unit's own "multibox-broadcast".
 */
void
lf_multibox_set_broadcast_actions(
	LfMultibox  *self,
	const gchar *patterns
);

/**
 * lf_multibox_action_is_broadcast:
 * @self: an #LfMultibox
 * @action: an input action
 *
 * Returns: %TRUE when @action is on the list and not one of the actions
 *   that are never broadcast
 */
gboolean
lf_multibox_action_is_broadcast(
	LfMultibox  *self,
	const gchar *action
);

/**
 * lf_multibox_set_broadcasting:
 * @self: an #LfMultibox
 * @on: whether the broadcast source (the leader, or the main box of a
 *   `--multibox` launch: lf_multibox_set_source()) sends its presses (on
 *   with a link; `/multibox off`, `/box broadcast off` and the
 *   "multibox-broadcast" action pause it)
 */
void
lf_multibox_set_broadcasting(
	LfMultibox *self,
	gboolean    on
);

/**
 * lf_multibox_get_broadcasting:
 * @self: an #LfMultibox
 *
 * Returns: whether this client's presses go out now (it is the source)
 */
gboolean
lf_multibox_get_broadcasting(LfMultibox *self);

/**
 * lf_multibox_get_replayed_count:
 * @self: an #LfMultibox
 *
 * Returns: actions a member replayed since it was made
 */
guint
lf_multibox_get_replayed_count(LfMultibox *self);

/**
 * lf_multibox_get_sent_count:
 * @self: an #LfMultibox
 *
 * Returns: presses a leader sent since it was made (one per press, not
 *   per member)
 */
guint
lf_multibox_get_sent_count(LfMultibox *self);

/**
 * lf_multibox_set_source:
 * @self: an #LfMultibox
 * @source: whose presses are broadcast
 *
 * M22 (U22.3): a box client of a `--multibox` launch sets this from the
 * box controller (the main box is the source); otherwise it stays
 * %LF_MULTIBOX_SOURCE_LEADER.
 */
void
lf_multibox_set_source(
	LfMultibox       *self,
	LfMultiboxSource  source
);

/**
 * lf_multibox_get_source:
 * @self: an #LfMultibox
 *
 * Returns: whose presses are broadcast
 */
LfMultiboxSource
lf_multibox_get_source(LfMultibox *self);

/**
 * lf_multibox_set_key_groups:
 * @self: an #LfMultibox
 * @spec: (nullable): `NAME=pattern,pattern;NAME=...` (multibox.key-groups)
 * @error: return location for a #GError
 *
 * M22 (U22.3): named groups of broadcast actions that
 * lf_multibox_set_group_enabled() switches one at a time.  With round
 * robin the `movement` group still goes to every box.
 *
 * Returns: %TRUE when taken; %FALSE with %LF_ERROR_INVALID_DATA (the old
 *   groups stay)
 */
gboolean
lf_multibox_set_key_groups(
	LfMultibox   *self,
	const gchar  *spec,
	GError      **error
);

/**
 * lf_multibox_has_key_group:
 * @self: an #LfMultibox
 * @group: a key group's name
 *
 * Returns: whether multibox.key-groups names it
 */
gboolean
lf_multibox_has_key_group(
	LfMultibox  *self,
	const gchar *group
);

/**
 * lf_multibox_set_group_enabled:
 * @self: an #LfMultibox
 * @group: a key group's name (one not defined holds nothing back)
 * @on: whether its actions are broadcast
 */
void
lf_multibox_set_group_enabled(
	LfMultibox  *self,
	const gchar *group,
	gboolean     on
);

/**
 * lf_multibox_set_disabled_groups:
 * @self: an #LfMultibox
 * @groups: (array zero-terminated=1) (nullable): the key groups switched
 *   off, the others on
 */
void
lf_multibox_set_disabled_groups(
	LfMultibox          *self,
	const gchar * const *groups
);

/**
 * lf_multibox_get_group_enabled:
 * @self: an #LfMultibox
 * @group: a key group's name
 *
 * Returns: whether the group's actions are broadcast
 */
gboolean
lf_multibox_get_group_enabled(
	LfMultibox  *self,
	const gchar *group
);

/**
 * lf_multibox_set_round_robin:
 * @self: an #LfMultibox
 * @on: each broadcast key press goes to the next box in turn (the
 *   `movement` key group still to all; the leader's link decides)
 */
void
lf_multibox_set_round_robin(
	LfMultibox *self,
	gboolean    on
);

/**
 * lf_multibox_get_round_robin:
 * @self: an #LfMultibox
 *
 * Returns: whether round robin is on
 */
gboolean
lf_multibox_get_round_robin(LfMultibox *self);

/**
 * lf_multibox_invite_peers:
 * @self: an #LfMultibox
 *
 * `/multibox invite`: a leader invites every client of its broadcast
 * group that reported a display name and is not in the player's group.
 *
 * Returns: the invitations sent
 */
guint
lf_multibox_invite_peers(LfMultibox *self);

/**
 * LfMultibox::follow-changed:
 * @multibox: the #LfMultibox
 * @account: (nullable): the account now followed, %NULL when it stopped
 *
 * `/follow` started or stopped (lf_multibox_get_stop_reason() says why).
 */

G_END_DECLS

#endif /* LF_MULTIBOX_H */
