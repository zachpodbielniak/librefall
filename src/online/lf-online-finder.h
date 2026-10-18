/*
 * lf-online-finder.h - the group finder: role queues, instances, the
 * client's view
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M19 unit U19.1.  The shared rules of the group finder (its enums, the
 * role masks, the seats of an activity, the content checks of its
 * messages) and #LfOnlineFinder, what a client knows of its queue, its
 * proposal and its instance.  The server's side is #LfServerFinder
 * (lf-server-finder.h).  See docs/online/finder.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_ONLINE_FINDER_H
#define LF_ONLINE_FINDER_H

#include <glib-object.h>
#include "lf-types.h"
#include "online/lf-online-client.h"

G_BEGIN_DECLS

/**
 * LF_FINDER_STATE_TYPE:
 *
 * The payload of %LF_ONLINE_OPCODE_FINDER_STATE: #LfFinderStatus,
 * #LfFinderKind, map x, map y, delve tier, the player's role mask,
 * seconds queued, accounts in that queue, the proposal's id (0: none),
 * its seconds left, the player's role (#LfBotRole), the activity's name,
 * the members (account, display name, #LfBotRole, #LfFinderMemberState,
 * whether a bot), the instance (0: none), its room key, the slain foes,
 * the objective (0: none) and whether it is completed.
 */
#define LF_FINDER_STATE_TYPE "(yyiiuuxuuuysa(ssyyb)tsuub)"

/**
 * LF_FINDER_DELVE_TIERS:
 *
 * Delve tiers (M12): 1 .. 11.
 */
#define LF_FINDER_DELVE_TIERS (11)

/**
 * LF_FINDER_GROUP_SIZE:
 *
 * The seats of a dungeon or delve group: a tank, a healer and three
 * damage dealers.
 */
#define LF_FINDER_GROUP_SIZE (5)

/**
 * LF_FINDER_MAX_NAME:
 *
 * The longest activity name, in bytes.
 */
#define LF_FINDER_MAX_NAME (48)

/**
 * LF_FINDER_MAX_QUEST:
 *
 * The longest quest name a member may share.
 */
#define LF_FINDER_MAX_QUEST (32)

/**
 * LF_FINDER_ROLES_ALL:
 *
 * The role mask of a player who takes any role: tank, healer and damage
 * (bit `1 << role` of #LfBotRole).
 */
#define LF_FINDER_ROLES_ALL (7u)

/**
 * LfFinderKind:
 * @LF_FINDER_KIND_DUNGEON: a dungeon run by a group of five (nick
 *   "dungeon")
 * @LF_FINDER_KIND_DELVE: an M12 delve of a tier, up to five (nick
 *   "delve")
 * @LF_FINDER_KIND_RAID: a dungeon run by a raid group (nick "raid")
 * @LF_FINDER_KIND_RANDOM: a dungeon of five the realm picks from
 *   finder-dungeons once the group is found (nick "random"; the map
 *   pixel of a queue is ignored)
 *
 * What a queue is for.
 */
typedef enum {
	LF_FINDER_KIND_DUNGEON,
	LF_FINDER_KIND_DELVE,
	LF_FINDER_KIND_RAID,
	LF_FINDER_KIND_RANDOM
} LfFinderKind;

GType lf_finder_kind_get_type(void) G_GNUC_CONST;
#define LF_TYPE_FINDER_KIND (lf_finder_kind_get_type())

/**
 * LfFinderCommand:
 * @LF_FINDER_COMMAND_QUEUE: queue for an activity (kind, map pixel, tier,
 *   roles, text the activity's name); a group's leader queues the group
 *   (nick "queue")
 * @LF_FINDER_COMMAND_LEAVE: leave the queue (the whole party's ticket)
 *   (nick "leave")
 * @LF_FINDER_COMMAND_ACCEPT: accept the proposed group (nick "accept")
 * @LF_FINDER_COMMAND_DECLINE: decline it (nick "decline")
 * @LF_FINDER_COMMAND_ROLES: set the roles the player offers (a role swap
 *   while queued or in an instance) (nick "roles")
 * @LF_FINDER_COMMAND_QUIT: leave the finder's group and its instance
 *   (nick "quit")
 * @LF_FINDER_COMMAND_STATUS: ask for the state (nick "status")
 * @LF_FINDER_COMMAND_SHARE: offer the quest named text to the group
 *   (nick "share")
 * @LF_FINDER_COMMAND_TAKE: tell the sharer that the quest named text was
 *   taken (nick "take")
 *
 * A client's request.
 */
typedef enum {
	LF_FINDER_COMMAND_QUEUE,
	LF_FINDER_COMMAND_LEAVE,
	LF_FINDER_COMMAND_ACCEPT,
	LF_FINDER_COMMAND_DECLINE,
	LF_FINDER_COMMAND_ROLES,
	LF_FINDER_COMMAND_QUIT,
	LF_FINDER_COMMAND_STATUS,
	LF_FINDER_COMMAND_SHARE,
	LF_FINDER_COMMAND_TAKE
} LfFinderCommand;

GType lf_finder_command_get_type(void) G_GNUC_CONST;
#define LF_TYPE_FINDER_COMMAND (lf_finder_command_get_type())

/**
 * LfFinderStatus:
 * @LF_FINDER_STATUS_IDLE: not queued, no instance (nick "idle")
 * @LF_FINDER_STATUS_QUEUED: waiting in a queue (nick "queued")
 * @LF_FINDER_STATUS_PROPOSED: a group was found: accept or decline
 *   (nick "proposed")
 * @LF_FINDER_STATUS_INSTANCE: a member of an instance (nick "instance")
 *
 * Where a player stands in the finder.
 */
typedef enum {
	LF_FINDER_STATUS_IDLE,
	LF_FINDER_STATUS_QUEUED,
	LF_FINDER_STATUS_PROPOSED,
	LF_FINDER_STATUS_INSTANCE
} LfFinderStatus;

GType lf_finder_status_get_type(void) G_GNUC_CONST;
#define LF_TYPE_FINDER_STATUS (lf_finder_status_get_type())

/**
 * LfFinderMemberState:
 * @LF_FINDER_MEMBER_PENDING: has not answered the proposal (nick
 *   "pending")
 * @LF_FINDER_MEMBER_ACCEPTED: accepted the proposal (nick "accepted")
 * @LF_FINDER_MEMBER_OUTSIDE: an instance member not inside (nick
 *   "outside")
 * @LF_FINDER_MEMBER_INSIDE: inside the instance (nick "inside")
 * @LF_FINDER_MEMBER_OFFLINE: an instance member who went offline and
 *   keeps the seat for a while (nick "offline")
 *
 * A member as the group sees it.
 */
typedef enum {
	LF_FINDER_MEMBER_PENDING,
	LF_FINDER_MEMBER_ACCEPTED,
	LF_FINDER_MEMBER_OUTSIDE,
	LF_FINDER_MEMBER_INSIDE,
	LF_FINDER_MEMBER_OFFLINE
} LfFinderMemberState;

GType lf_finder_member_state_get_type(void) G_GNUC_CONST;
#define LF_TYPE_FINDER_MEMBER_STATE (lf_finder_member_state_get_type())

/**
 * LfFinderEventKind:
 * @LF_FINDER_EVENT_QUEUED: the player (and the party) joined a queue;
 *   number: accounts in it (nick "queued")
 * @LF_FINDER_EVENT_LEFT: the player left the queue; name: who took the
 *   party out, text why ("left", "offline", "roles") (nick "left")
 * @LF_FINDER_EVENT_EXPIRED: the queue's or the proposal's time ran out
 *   (nick "expired")
 * @LF_FINDER_EVENT_PROPOSED: a group was found; number: seconds to
 *   answer (nick "proposed")
 * @LF_FINDER_EVENT_DECLINED: name declined (or did not answer) the
 *   proposal; the others are back in the queue at their place (nick
 *   "declined")
 * @LF_FINDER_EVENT_FORMED: the group and its instance are ready; text:
 *   the room key (nick "formed")
 * @LF_FINDER_EVENT_PROGRESS: a foe of the instance fell; number: foes
 *   slain (nick "progress")
 * @LF_FINDER_EVENT_COMPLETED: the shared quest of the instance is done;
 *   number: the gold each member got (nick "completed")
 * @LF_FINDER_EVENT_JOINED: name took a seat of the instance (a newcomer,
 *   a returning member or a bot) (nick "joined")
 * @LF_FINDER_EVENT_DEPARTED: name left the instance's group; text why
 *   ("quit", "offline", "left-group") (nick "departed")
 * @LF_FINDER_EVENT_CLOSED: the instance closed (nick "closed")
 * @LF_FINDER_EVENT_REFUSED: the request was refused; text why (nick
 *   "refused")
 * @LF_FINDER_EVENT_ROLES: name now offers the roles of number (nick
 *   "roles")
 * @LF_FINDER_EVENT_QUEST_OFFER: name shares the quest text (nick
 *   "quest-offer")
 * @LF_FINDER_EVENT_QUEST_TAKEN: name took the quest text the player
 *   shared (nick "quest-taken")
 *
 * What the server tells about the finder.
 */
typedef enum {
	LF_FINDER_EVENT_QUEUED,
	LF_FINDER_EVENT_LEFT,
	LF_FINDER_EVENT_EXPIRED,
	LF_FINDER_EVENT_PROPOSED,
	LF_FINDER_EVENT_DECLINED,
	LF_FINDER_EVENT_FORMED,
	LF_FINDER_EVENT_PROGRESS,
	LF_FINDER_EVENT_COMPLETED,
	LF_FINDER_EVENT_JOINED,
	LF_FINDER_EVENT_DEPARTED,
	LF_FINDER_EVENT_CLOSED,
	LF_FINDER_EVENT_REFUSED,
	LF_FINDER_EVENT_ROLES,
	LF_FINDER_EVENT_QUEST_OFFER,
	LF_FINDER_EVENT_QUEST_TAKEN
} LfFinderEventKind;

GType lf_finder_event_kind_get_type(void) G_GNUC_CONST;
#define LF_TYPE_FINDER_EVENT_KIND (lf_finder_event_kind_get_type())

/* ------------------------------------------------------------------ */
/* Shared rules                                                       */

/**
 * lf_finder_get_slots:
 * @kind: the activity
 * @raid_size: the seats of a raid (6 .. %LF_RAID_MAX_MEMBERS; ignored
 *   for dungeons and delves)
 * @out_slots: (out caller-allocates) (array fixed-size=3): seats per
 *   #LfBotRole (tank, healer, damage)
 *
 * The seats of an activity: a dungeon or a delve takes a tank, a healer
 * and three damage dealers; a raid two tanks, a healer for every five
 * seats (at least two) and damage dealers in the rest.
 *
 * Returns: the number of seats
 */
guint
lf_finder_get_slots(
	LfFinderKind  kind,
	guint         raid_size,
	guint        *out_slots
);

/**
 * lf_finder_roles_from_string:
 * @text: role names separated by spaces or commas ("tank healer",
 *   "any", "all")
 * @out_mask: (out): the role mask
 *
 * Returns: whether every word names a role (an empty text is no roles)
 */
gboolean
lf_finder_roles_from_string(
	const gchar *text,
	guint       *out_mask
);

/**
 * lf_finder_roles_to_string:
 * @mask: a role mask
 *
 * Returns: (transfer full): the role names, separated by spaces
 */
gchar *
lf_finder_roles_to_string(guint mask);

/**
 * lf_finder_delve_tag:
 * @instance: the instance's id
 * @tier: the delve tier
 * @party: the group's size (1 .. 5)
 * @seed: the layout seed
 * @size: the layout size (lf_delve_layout_build())
 *
 * The instance tag of a finder delve, "f<id>-t<tier>-p<party>-s<seed>-n<size>":
 * the client builds the same delve layout from it, the server plans and
 * scales the room by it.
 *
 * Returns: (transfer full): the tag
 */
gchar *
lf_finder_delve_tag(
	guint64 instance,
	guint   tier,
	guint   party,
	guint32 seed,
	guint   size
);

/**
 * lf_finder_parse_delve_tag:
 * @tag: (nullable): an instance tag
 * @out_tier: (out) (optional): the delve tier
 * @out_party: (out) (optional): the group's size
 * @out_seed: (out) (optional): the layout seed
 * @out_size: (out) (optional): the layout size
 *
 * Returns: whether @tag is a finder delve's tag with values in range
 */
gboolean
lf_finder_parse_delve_tag(
	const gchar *tag,
	guint       *out_tier,
	guint       *out_party,
	guint32     *out_seed,
	guint       *out_size
);

/**
 * lf_finder_tag_is_finder:
 * @tag: (nullable): an instance tag
 *
 * Returns: whether @tag is the group finder's ("f" and digits, then
 *   anything after a '-')
 */
gboolean
lf_finder_tag_is_finder(const gchar *tag);

/**
 * lf_finder_validate_payload:
 * @opcode: %LF_ONLINE_OPCODE_FINDER, %LF_ONLINE_OPCODE_FINDER_STATE or
 *   %LF_ONLINE_OPCODE_FINDER_EVENT
 * @payload: a payload of the opcode's type
 *
 * The content checks of the finder's messages (lf_online_validate()
 * calls it): enums in range, map pixels on the map, tiers, role masks,
 * names and keys.
 *
 * Returns: whether the payload is well formed
 */
gboolean
lf_finder_validate_payload(
	guint     opcode,
	GVariant *payload
);

/* ------------------------------------------------------------------ */
/* LfOnlineFinder: the client's view                                  */

#define LF_TYPE_ONLINE_FINDER (lf_online_finder_get_type())

G_DECLARE_FINAL_TYPE(LfOnlineFinder, lf_online_finder, LF, ONLINE_FINDER, GObject)

/**
 * lf_online_finder_get_for_client:
 * @client: an #LfOnlineClient
 *
 * The finder view of @client, made on first use and owned by the client.
 * Signals: #LfOnlineFinder::changed (a new state arrived),
 * #LfOnlineFinder::event (kind, name, activity, text, number).
 *
 * Returns: (transfer none): the view
 */
LfOnlineFinder *
lf_online_finder_get_for_client(LfOnlineClient *client);

/**
 * lf_online_finder_get_client:
 * @self: an #LfOnlineFinder
 *
 * Returns: (transfer none) (nullable): its client, %NULL once gone
 */
LfOnlineClient *
lf_online_finder_get_client(LfOnlineFinder *self);

/**
 * lf_online_finder_request:
 * @self: an #LfOnlineFinder
 * @command: what to do
 * @kind: the activity's kind (queue)
 * @map_x: the activity's map pixel (queue)
 * @map_y: the activity's map pixel (queue)
 * @tier: the delve tier (queue a delve), else 0
 * @roles: the role mask (queue, roles)
 * @text: (nullable): the activity's name (queue) or a quest (share, take)
 *
 * Sends a finder request.  The answer is a new state or an event.
 *
 * Returns: whether it was sent (online)
 */
gboolean
lf_online_finder_request(
	LfOnlineFinder  *self,
	LfFinderCommand  command,
	LfFinderKind     kind,
	gint             map_x,
	gint             map_y,
	guint            tier,
	guint            roles,
	const gchar     *text
);

/**
 * lf_online_finder_get_status:
 * @self: an #LfOnlineFinder
 *
 * Returns: where the player stands (idle until the server says more)
 */
LfFinderStatus
lf_online_finder_get_status(LfOnlineFinder *self);

/**
 * lf_online_finder_get_activity:
 * @self: an #LfOnlineFinder
 * @out_kind: (out) (optional): its kind
 * @out_map_x: (out) (optional): its map pixel
 * @out_map_y: (out) (optional): its map pixel
 * @out_tier: (out) (optional): the delve tier (0: none)
 *
 * Returns: (transfer none) (nullable): the name of the activity queued
 *   for, proposed or in an instance; %NULL when idle
 */
const gchar *
lf_online_finder_get_activity(
	LfOnlineFinder *self,
	LfFinderKind   *out_kind,
	gint           *out_map_x,
	gint           *out_map_y,
	guint          *out_tier
);

/**
 * lf_online_finder_get_roles:
 * @self: an #LfOnlineFinder
 *
 * Returns: the role mask the server holds for the player
 */
guint
lf_online_finder_get_roles(LfOnlineFinder *self);

/**
 * lf_online_finder_get_role:
 * @self: an #LfOnlineFinder
 *
 * Returns: the player's role in the proposal or instance (#LfBotRole)
 */
gint
lf_online_finder_get_role(LfOnlineFinder *self);

/**
 * lf_online_finder_get_wait:
 * @self: an #LfOnlineFinder
 * @out_queued: (out) (optional): accounts waiting in the same queue
 *
 * Returns: seconds the player has been queued (as of the last state)
 */
gint64
lf_online_finder_get_wait(
	LfOnlineFinder *self,
	guint          *out_queued
);

/**
 * lf_online_finder_get_proposal:
 * @self: an #LfOnlineFinder
 * @out_seconds: (out) (optional): seconds left to answer (as of the last
 *   state)
 *
 * Returns: the proposal's id, 0 for none
 */
guint
lf_online_finder_get_proposal(
	LfOnlineFinder *self,
	guint          *out_seconds
);

/**
 * lf_online_finder_get_members:
 * @self: an #LfOnlineFinder
 *
 * Returns: (transfer none): a(ssyyb) of the proposal's or instance's
 *   members: account, display name, #LfBotRole, #LfFinderMemberState,
 *   bot
 */
GVariant *
lf_online_finder_get_members(LfOnlineFinder *self);

/**
 * lf_online_finder_get_instance:
 * @self: an #LfOnlineFinder
 * @out_room: (out) (optional) (transfer none): the instance's room key
 *
 * Returns: the instance's id, 0 for none
 */
guint64
lf_online_finder_get_instance(
	LfOnlineFinder  *self,
	const gchar    **out_room
);

/**
 * lf_online_finder_get_progress:
 * @self: an #LfOnlineFinder
 * @out_objective: (out) (optional): foes to slay (0: no objective)
 * @out_completed: (out) (optional): whether the quest is done
 *
 * Returns: foes slain in the instance
 */
guint
lf_online_finder_get_progress(
	LfOnlineFinder *self,
	guint          *out_objective,
	gboolean       *out_completed
);

/**
 * lf_online_finder_get_offers:
 * @self: an #LfOnlineFinder
 *
 * Returns: (transfer none): a(ss) of the quests group members offered
 *   (sharer's display name, quest name), newest last
 */
GVariant *
lf_online_finder_get_offers(LfOnlineFinder *self);

/**
 * lf_online_finder_forget_offer:
 * @self: an #LfOnlineFinder
 * @quest: a quest name
 *
 * Removes an offer (taken or refused).
 *
 * Returns: whether there was one
 */
gboolean
lf_online_finder_forget_offer(
	LfOnlineFinder *self,
	const gchar    *quest
);

G_END_DECLS

#endif /* LF_ONLINE_FINDER_H */
