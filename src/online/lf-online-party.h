/*
 * lf-online-party.h - parties and raid groups: the shared rules, the
 * group messages and the client's view of its group
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M16 unit U16.3.  Groups are run by the server (#LfServerGroups on
 * libregnum's LrgMmoGroup); a client sends commands (invite, accept,
 * leave, kick, promote, raid, move, loot rule, ready check, rolls), its
 * player's vitals, its kills and the bodies it loots, and receives the
 * group's state, its events, loot rolls and awards and the kill credit
 * of the members near it.  #LfOnlineParty is that view; the game's side
 * (party frames, map pins, slash commands, credit, loot) lives with the
 * online feature.  See docs/online/parties.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_ONLINE_PARTY_H
#define LF_ONLINE_PARTY_H

#include <glib-object.h>

#include "lf-types.h"
#include "items/lf-item-tier.h"
#include "online/lf-online-client.h"

G_BEGIN_DECLS

/**
 * LF_PARTY_MAX_MEMBERS:
 * The members of a party, its leader included.
 */
#define LF_PARTY_MAX_MEMBERS (5)

/**
 * LF_RAID_MAX_MEMBERS:
 * The members of a raid group, its leader included.
 */
#define LF_RAID_MAX_MEMBERS (40)

/**
 * LF_RAID_SUBGROUP_SIZE:
 * The members of one subgroup of a raid (eight subgroups of five).
 */
#define LF_RAID_SUBGROUP_SIZE (5)

/**
 * LF_PARTY_INVITE_SECONDS:
 * How long an invitation stays open.
 */
#define LF_PARTY_INVITE_SECONDS (60)

/**
 * LF_PARTY_READY_SECONDS:
 * How long a ready check waits for answers.
 */
#define LF_PARTY_READY_SECONDS (30)

/**
 * LF_PARTY_ROLL_SECONDS:
 * How long a need / greed roll (or the master looter) has to answer.
 */
#define LF_PARTY_ROLL_SECONDS (30)

/**
 * LF_PARTY_PORTAL_SECONDS:
 * How long a member's Portal Stone portal stays open to follow.
 */
#define LF_PARTY_PORTAL_SECONDS (60)

/**
 * LF_PARTY_ROLL_VALUE:
 * Without gear tiers (a classic item, %LF_ITEM_TIER_NONE), items worth at
 * least this much gold are rolled for under need / greed.
 */
#define LF_PARTY_ROLL_VALUE (200)

/**
 * LF_PARTY_LOOT_ITEMS:
 * The most items one loot message may offer.
 */
#define LF_PARTY_LOOT_ITEMS (16)

/**
 * LF_PARTY_ITEM_STATE_LIMIT:
 * The largest serialised item state a loot message may carry, in bytes.
 */
#define LF_PARTY_ITEM_STATE_LIMIT (8192)

/**
 * LF_PARTY_LOOT_LIMIT:
 * The largest loot message payload, in bytes.
 */
#define LF_PARTY_LOOT_LIMIT (LF_PARTY_LOOT_ITEMS * (LF_PARTY_ITEM_STATE_LIMIT + 128) + 256)

/**
 * LF_PARTY_MAX_VITAL:
 * The largest health, magicka or fatigue a vitals message may carry.
 */
#define LF_PARTY_MAX_VITAL (100000)

/**
 * LfPartyKind:
 * @LF_PARTY_KIND_PARTY: a party of up to %LF_PARTY_MAX_MEMBERS
 * @LF_PARTY_KIND_RAID: a raid group of up to %LF_RAID_MAX_MEMBERS in
 *   subgroups of %LF_RAID_SUBGROUP_SIZE
 *
 * What kind of group (nicks "party", "raid").
 */
typedef enum {
	LF_PARTY_KIND_PARTY,
	LF_PARTY_KIND_RAID
} LfPartyKind;

GType lf_party_kind_get_type(void) G_GNUC_CONST;
#define LF_TYPE_PARTY_KIND (lf_party_kind_get_type())

/**
 * LfPartyLootRule:
 * @LF_PARTY_LOOT_FREE_FOR_ALL: whoever loots a body keeps it (the
 *   default, and solo play)
 * @LF_PARTY_LOOT_ROUND_ROBIN: each item of a body goes to the next member
 *   near the looter in turn
 * @LF_PARTY_LOOT_MASTER_LOOTER: the master looter hands out every item
 * @LF_PARTY_LOOT_NEED_GREED: items of the threshold tier and above (worth
 *   %LF_PARTY_ROLL_VALUE without tiers) are rolled for by the members
 *   near the looter: need beats greed, the highest roll wins; the rest
 *   stay with the looter
 *
 * How a group shares the bodies its members loot (nicks
 * "free-for-all", "round-robin", "master-looter", "need-greed").
 */
typedef enum {
	LF_PARTY_LOOT_FREE_FOR_ALL,
	LF_PARTY_LOOT_ROUND_ROBIN,
	LF_PARTY_LOOT_MASTER_LOOTER,
	LF_PARTY_LOOT_NEED_GREED
} LfPartyLootRule;

GType lf_party_loot_rule_get_type(void) G_GNUC_CONST;
#define LF_TYPE_PARTY_LOOT_RULE (lf_party_loot_rule_get_type())

/**
 * LfPartyRollChoice:
 * @LF_PARTY_ROLL_PASS: does not want it (also the answer of silence)
 * @LF_PARTY_ROLL_GREED: wants it
 * @LF_PARTY_ROLL_NEED: needs it (beats every greed)
 * @LF_PARTY_ROLL_ASSIGNED: the master looter gave it (awards only)
 * @LF_PARTY_ROLL_KEPT: nobody rolled: the looter keeps it, or the rule
 *   gave it straight away (awards only)
 *
 * An answer to a loot roll (nicks "pass", "greed", "need", "assigned",
 * "kept").
 */
typedef enum {
	LF_PARTY_ROLL_PASS,
	LF_PARTY_ROLL_GREED,
	LF_PARTY_ROLL_NEED,
	LF_PARTY_ROLL_ASSIGNED,
	LF_PARTY_ROLL_KEPT
} LfPartyRollChoice;

GType lf_party_roll_choice_get_type(void) G_GNUC_CONST;
#define LF_TYPE_PARTY_ROLL_CHOICE (lf_party_roll_choice_get_type())

/**
 * LfPartyReady:
 * @LF_PARTY_READY_UNKNOWN: no answer (or no ready check)
 * @LF_PARTY_READY_YES: ready
 * @LF_PARTY_READY_NO: not ready
 *
 * A member's answer to the ready check (nicks "unknown", "yes", "no").
 */
typedef enum {
	LF_PARTY_READY_UNKNOWN,
	LF_PARTY_READY_YES,
	LF_PARTY_READY_NO
} LfPartyReady;

GType lf_party_ready_get_type(void) G_GNUC_CONST;
#define LF_TYPE_PARTY_READY (lf_party_ready_get_type())

/**
 * LfPartyCommand:
 * @LF_PARTY_COMMAND_INVITE: invite the target (an online player's account
 *   or display name); forms a party when the player has none
 * @LF_PARTY_COMMAND_ACCEPT: join the group of the target inviter (empty:
 *   the latest invitation)
 * @LF_PARTY_COMMAND_DECLINE: refuse the target's invitation (empty: the
 *   latest)
 * @LF_PARTY_COMMAND_LEAVE: leave the group
 * @LF_PARTY_COMMAND_KICK: the leader removes the target
 * @LF_PARTY_COMMAND_PROMOTE: the leader makes the target leader
 * @LF_PARTY_COMMAND_RAID: the leader turns the party into a raid group
 * @LF_PARTY_COMMAND_PARTY: the leader turns the raid back into a party
 *   (at most %LF_PARTY_MAX_MEMBERS members)
 * @LF_PARTY_COMMAND_MOVE: the leader moves the target to subgroup number
 * @LF_PARTY_COMMAND_LOOT_RULE: the leader sets the rule (number, a
 *   #LfPartyLootRule), the master looter (target; empty: the leader) and
 *   the threshold (text, an #LfItemTier nick; empty: unchanged)
 * @LF_PARTY_COMMAND_READY_CHECK: the leader asks who is ready
 * @LF_PARTY_COMMAND_READY: answer the ready check (number 1 yes, 0 no)
 * @LF_PARTY_COMMAND_ROLL: answer roll number with text "need", "greed" or
 *   "pass"
 * @LF_PARTY_COMMAND_ASSIGN: the master looter gives roll number to the
 *   target
 * @LF_PARTY_COMMAND_PORTAL: the player's Portal Stone opened a portal
 *   to text (the place's name) at map pixel number (y * 1000 + x); the
 *   members near may follow
 *
 * A group command (the first field of %LF_ONLINE_OPCODE_PARTY; nicks
 * "invite" .. "assign").
 */
typedef enum {
	LF_PARTY_COMMAND_INVITE,
	LF_PARTY_COMMAND_ACCEPT,
	LF_PARTY_COMMAND_DECLINE,
	LF_PARTY_COMMAND_LEAVE,
	LF_PARTY_COMMAND_KICK,
	LF_PARTY_COMMAND_PROMOTE,
	LF_PARTY_COMMAND_RAID,
	LF_PARTY_COMMAND_PARTY,
	LF_PARTY_COMMAND_MOVE,
	LF_PARTY_COMMAND_LOOT_RULE,
	LF_PARTY_COMMAND_READY_CHECK,
	LF_PARTY_COMMAND_READY,
	LF_PARTY_COMMAND_ROLL,
	LF_PARTY_COMMAND_ASSIGN,
	LF_PARTY_COMMAND_PORTAL
} LfPartyCommand;

GType lf_party_command_get_type(void) G_GNUC_CONST;
#define LF_TYPE_PARTY_COMMAND (lf_party_command_get_type())

/**
 * LfPartyEventKind:
 * @LF_PARTY_EVENT_INVITED: the player was invited (account and name: the
 *   inviter; number: seconds to answer)
 * @LF_PARTY_EVENT_DECLINED: the invitee refused
 * @LF_PARTY_EVENT_LAPSED: an invitation lapsed (to both sides)
 * @LF_PARTY_EVENT_JOINED: a member joined
 * @LF_PARTY_EVENT_LEFT: a member left (or was dropped while offline too
 *   long)
 * @LF_PARTY_EVENT_KICKED: a member was removed by the leader
 * @LF_PARTY_EVENT_PROMOTED: a new leader
 * @LF_PARTY_EVENT_DISBANDED: the group is gone
 * @LF_PARTY_EVENT_RAID: the party became a raid group
 * @LF_PARTY_EVENT_PARTY: the raid became a party
 * @LF_PARTY_EVENT_MOVED: a member changed subgroup (number)
 * @LF_PARTY_EVENT_LOOT_RULE: the loot rule changed (number: the rule;
 *   text: its nick)
 * @LF_PARTY_EVENT_READY_CHECK: a ready check started (number: its id;
 *   account and name: who asked)
 * @LF_PARTY_EVENT_READY_DONE: the ready check ended (number: members
 *   ready; text: who was not)
 * @LF_PARTY_EVENT_REFUSED: the player's command was refused (text: why)
 * @LF_PARTY_EVENT_ONLINE: a member came back
 * @LF_PARTY_EVENT_OFFLINE: a member went offline (stays in the group)
 * @LF_PARTY_EVENT_PORTAL: a member near the player opened a Portal Stone
 *   portal (text: the place; number: its map pixel, y * 1000 + x), open
 *   for %LF_PARTY_PORTAL_SECONDS
 *
 * What a %LF_ONLINE_OPCODE_PARTY_EVENT tells (nicks "invited" ..
 * "offline").
 */
typedef enum {
	LF_PARTY_EVENT_INVITED,
	LF_PARTY_EVENT_DECLINED,
	LF_PARTY_EVENT_LAPSED,
	LF_PARTY_EVENT_JOINED,
	LF_PARTY_EVENT_LEFT,
	LF_PARTY_EVENT_KICKED,
	LF_PARTY_EVENT_PROMOTED,
	LF_PARTY_EVENT_DISBANDED,
	LF_PARTY_EVENT_RAID,
	LF_PARTY_EVENT_PARTY,
	LF_PARTY_EVENT_MOVED,
	LF_PARTY_EVENT_LOOT_RULE,
	LF_PARTY_EVENT_READY_CHECK,
	LF_PARTY_EVENT_READY_DONE,
	LF_PARTY_EVENT_REFUSED,
	LF_PARTY_EVENT_ONLINE,
	LF_PARTY_EVENT_OFFLINE,
	LF_PARTY_EVENT_PORTAL
} LfPartyEventKind;

GType lf_party_event_kind_get_type(void) G_GNUC_CONST;
#define LF_TYPE_PARTY_EVENT_KIND (lf_party_event_kind_get_type())

/* ------------------------------------------------------------------ */
/* Rules shared by the server and the client                          */

/**
 * lf_party_validate_payload:
 * @opcode: one of the group opcodes (%LF_ONLINE_OPCODE_PARTY ..
 *   %LF_ONLINE_OPCODE_CREDIT)
 * @payload: a payload already checked for the opcode's type
 *
 * The content checks of the group messages: enums in range, strings in
 * UTF-8 within their limits, accounts and room keys well formed, vitals
 * within their maximum, at most %LF_PARTY_LOOT_ITEMS items of at most
 * %LF_PARTY_ITEM_STATE_LIMIT bytes, finite coordinates.  Used by
 * lf_online_validate().
 *
 * Returns: %TRUE when the payload is acceptable
 */
gboolean
lf_party_validate_payload(
	guint     opcode,
	GVariant *payload
);

/**
 * lf_party_item_is_rollable:
 * @tier: the item's tier
 * @value: the item's value in gold
 * @threshold: the group's roll threshold
 *
 * Whether need / greed rolls for an item: a tiered item of @threshold or
 * better, an untiered one (%LF_ITEM_TIER_NONE, loot.tiers off) worth at
 * least %LF_PARTY_ROLL_VALUE.
 *
 * Returns: %TRUE to roll
 */
gboolean
lf_party_item_is_rollable(
	LfItemTier tier,
	guint      value,
	LfItemTier threshold
);

/**
 * lf_party_roll_winner:
 * @choices: (array length=n): each roller's #LfPartyRollChoice
 * @rolls: (array length=n): each roller's roll (1 .. 100)
 * @n: the rollers
 *
 * Need beats greed, a higher roll beats a lower one, and the first of
 * equal rolls wins (the server orders the rollers by account).
 *
 * Returns: the index of the winner, or -1 when everybody passed
 */
gint
lf_party_roll_winner(
	const LfPartyRollChoice *choices,
	const guint             *rolls,
	guint                    n
);

/**
 * lf_party_round_robin_next:
 * @members: (array zero-terminated=1): the group's members in order
 * @eligible: (array zero-terminated=1): who may receive (near the looter)
 * @cursor: (inout): the rotation, advanced past the winner
 *
 * The next eligible member in turn, starting at @cursor and wrapping.
 *
 * Returns: the index of the winner in @members, or -1 when nobody of
 *   @members is eligible
 */
gint
lf_party_round_robin_next(
	const gchar * const *members,
	const gchar * const *eligible,
	guint               *cursor
);

/* ------------------------------------------------------------------ */
/* LfPartyMember                                                      */

/**
 * LfPartyMember:
 * @account: the member's account
 * @display_name: what the others see
 * @subgroup: the raid subgroup (from 1), 0 in a party
 * @online: whether the member is playing now
 * @ready: the answer to the running ready check
 * @health: current health
 * @max_health: maximum health
 * @magicka: current magicka
 * @max_magicka: maximum magicka
 * @fatigue: current fatigue
 * @max_fatigue: maximum fatigue
 * @level: the character's level
 * @room: the room key the member is in ("" offline or nowhere)
 * @position: the member's position in the room's frame
 *
 * One member of the client's group as the server last told it.  A
 * reference-counted boxed type.
 */
typedef struct {
	/*< private >*/
	gint          ref_count;
	/*< public >*/
	gchar        *account;
	gchar        *display_name;
	guint         subgroup;
	gboolean      online;
	LfPartyReady  ready;
	guint         health;
	guint         max_health;
	guint         magicka;
	guint         max_magicka;
	guint         fatigue;
	guint         max_fatigue;
	guint         level;
	gchar        *room;
	gdouble       position[3];
} LfPartyMember;

GType lf_party_member_get_type(void) G_GNUC_CONST;
#define LF_TYPE_PARTY_MEMBER (lf_party_member_get_type())

/**
 * lf_party_member_ref:
 * @self: a member
 *
 * Returns: (transfer full): @self
 */
LfPartyMember *
lf_party_member_ref(LfPartyMember *self);

/**
 * lf_party_member_unref:
 * @self: (transfer full): a member
 */
void
lf_party_member_unref(LfPartyMember *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfPartyMember, lf_party_member_unref)

/* ------------------------------------------------------------------ */
/* LfOnlineParty                                                      */

#define LF_TYPE_ONLINE_PARTY (lf_online_party_get_type())
G_DECLARE_FINAL_TYPE(LfOnlineParty, lf_online_party, LF, ONLINE_PARTY, GObject)

/**
 * lf_online_party_get_for_client:
 * @client: an #LfOnlineClient
 *
 * The client's group view, created on first use and kept as its object
 * data: it listens to the client's #LfOnlineClient::message and forgets
 * the group when the client leaves the realm.
 *
 * Returns: (transfer none): the view
 */
LfOnlineParty *
lf_online_party_get_for_client(LfOnlineClient *client);

/**
 * lf_online_party_get_client:
 * @self: an #LfOnlineParty
 *
 * Returns: (transfer none) (nullable): the client (%NULL once finalised)
 */
LfOnlineClient *
lf_online_party_get_client(LfOnlineParty *self);

/**
 * lf_online_party_send:
 * @self: an #LfOnlineParty
 * @command: the command
 * @target: (nullable): its target (account or display name)
 * @text: (nullable): its text argument
 * @number: its number argument
 *
 * Sends a group command; the server's answer comes as state and events
 * (a refusal is %LF_PARTY_EVENT_REFUSED).
 *
 * Returns: %FALSE when not online (nothing sent)
 */
gboolean
lf_online_party_send(
	LfOnlineParty  *self,
	LfPartyCommand  command,
	const gchar    *target,
	const gchar    *text,
	guint           number
);

/**
 * lf_online_party_invite:
 * @self: an #LfOnlineParty
 * @name: an online player's account or display name
 *
 * Returns: %FALSE when not online
 */
gboolean
lf_online_party_invite(
	LfOnlineParty *self,
	const gchar   *name
);

/**
 * lf_online_party_answer_invite:
 * @self: an #LfOnlineParty
 * @inviter: (nullable): the inviter's account, %NULL for the latest
 * @accept: join, or refuse
 *
 * Returns: %FALSE when not online
 */
gboolean
lf_online_party_answer_invite(
	LfOnlineParty *self,
	const gchar   *inviter,
	gboolean       accept
);

/**
 * lf_online_party_roll:
 * @self: an #LfOnlineParty
 * @roll: a roll id (0: the oldest open roll)
 * @choice: %LF_PARTY_ROLL_NEED, %LF_PARTY_ROLL_GREED or
 *   %LF_PARTY_ROLL_PASS
 *
 * Returns: %FALSE when not online, without an open roll, or for another
 *   choice
 */
gboolean
lf_online_party_roll(
	LfOnlineParty     *self,
	guint              roll,
	LfPartyRollChoice  choice
);

/**
 * lf_online_party_report_vitals:
 * @self: an #LfOnlineParty
 * @health: current health
 * @max_health: maximum health
 * @magicka: current magicka
 * @max_magicka: maximum magicka
 * @fatigue: current fatigue
 * @max_fatigue: maximum fatigue
 * @level: the level
 *
 * Sends the player's vitals when in a group and they changed (values are
 * clamped to their maximum and %LF_PARTY_MAX_VITAL).
 *
 * Returns: %TRUE when sent
 */
gboolean
lf_online_party_report_vitals(
	LfOnlineParty *self,
	gint           health,
	gint           max_health,
	gint           magicka,
	gint           max_magicka,
	gint           fatigue,
	gint           max_fatigue,
	gint           level
);

/**
 * lf_online_party_report_kill:
 * @self: an #LfOnlineParty
 * @mobile_id: the foe's mobile id (-1 for none)
 * @name: (nullable): the foe's name
 *
 * Tells the server the player killed a foe, for the kill credit of the
 * members near.  Nothing is sent outside a group.
 *
 * Returns: %TRUE when sent
 */
gboolean
lf_online_party_report_kill(
	LfOnlineParty *self,
	gint           mobile_id,
	const gchar   *name
);

/**
 * lf_online_party_offer_loot:
 * @self: an #LfOnlineParty
 * @source: (nullable): what was looted (a body's name)
 * @items: (element-type LfItem): the items, at most %LF_PARTY_LOOT_ITEMS
 *
 * Hands a body's items to the group's loot rule; the awards come back as
 * #LfOnlineParty::award (the winner's carries the item).
 *
 * Returns: %TRUE when sent (in a group whose rule is not free-for-all)
 */
gboolean
lf_online_party_offer_loot(
	LfOnlineParty *self,
	const gchar   *source,
	GPtrArray     *items
);

/**
 * lf_online_party_in_group:
 * @self: an #LfOnlineParty
 *
 * Returns: %TRUE in a party or a raid group
 */
gboolean
lf_online_party_in_group(LfOnlineParty *self);

/**
 * lf_online_party_get_kind:
 * @self: an #LfOnlineParty
 *
 * Returns: the group's kind
 */
LfPartyKind
lf_online_party_get_kind(LfOnlineParty *self);

/**
 * lf_online_party_get_leader:
 * @self: an #LfOnlineParty
 *
 * Returns: (nullable): the leader's account, %NULL outside a group
 */
const gchar *
lf_online_party_get_leader(LfOnlineParty *self);

/**
 * lf_online_party_is_leader:
 * @self: an #LfOnlineParty
 *
 * Returns: %TRUE when the player leads its group
 */
gboolean
lf_online_party_is_leader(LfOnlineParty *self);

/**
 * lf_online_party_get_loot_rule:
 * @self: an #LfOnlineParty
 *
 * Returns: the group's loot rule (free-for-all outside a group)
 */
LfPartyLootRule
lf_online_party_get_loot_rule(LfOnlineParty *self);

/**
 * lf_online_party_get_master_looter:
 * @self: an #LfOnlineParty
 *
 * Returns: (nullable): the master looter's account
 */
const gchar *
lf_online_party_get_master_looter(LfOnlineParty *self);

/**
 * lf_online_party_get_threshold:
 * @self: an #LfOnlineParty
 *
 * Returns: the need / greed threshold tier
 */
LfItemTier
lf_online_party_get_threshold(LfOnlineParty *self);

/**
 * lf_online_party_get_ready_check:
 * @self: an #LfOnlineParty
 *
 * Returns: the running ready check's id, 0 for none
 */
guint
lf_online_party_get_ready_check(LfOnlineParty *self);

/**
 * lf_online_party_get_members:
 * @self: an #LfOnlineParty
 *
 * Returns: (transfer container) (element-type LfPartyMember): the
 *   members in the server's order (the player included)
 */
GPtrArray *
lf_online_party_get_members(LfOnlineParty *self);

/**
 * lf_online_party_get_member:
 * @self: an #LfOnlineParty
 * @account: an account
 *
 * Returns: (transfer none) (nullable): the member
 */
LfPartyMember *
lf_online_party_get_member(
	LfOnlineParty *self,
	const gchar   *account
);

/**
 * lf_online_party_get_invites:
 * @self: an #LfOnlineParty
 *
 * Returns: (transfer full): the inviters' accounts of the open
 *   invitations, the latest first
 */
gchar **
lf_online_party_get_invites(LfOnlineParty *self);

/**
 * lf_online_party_get_rolls:
 * @self: an #LfOnlineParty
 *
 * Returns: (transfer full) (element-type guint): the ids of the open
 *   rolls and assignments, oldest first
 */
GArray *
lf_online_party_get_rolls(LfOnlineParty *self);

/**
 * lf_online_party_get_roll:
 * @self: an #LfOnlineParty
 * @roll: a roll id
 * @item: (out) (optional) (transfer none): the item's name
 * @tier: (out) (optional): its tier
 * @assign: (out) (optional): %TRUE when the player assigns it (master
 *   looter)
 *
 * Returns: %TRUE when @roll is open
 */
gboolean
lf_online_party_get_roll(
	LfOnlineParty  *self,
	guint           roll,
	const gchar   **item,
	LfItemTier     *tier,
	gboolean       *assign
);

/**
 * lf_online_party_get_portal:
 * @self: an #LfOnlineParty
 * @map_x: (out) (optional): the portal's map pixel X
 * @map_y: (out) (optional): the portal's map pixel Y
 * @place: (out) (optional) (transfer none): the place's name
 * @opener: (out) (optional) (transfer none): who opened it
 *
 * The latest Portal Stone portal a member near the player opened, while
 * it is open (%LF_PARTY_PORTAL_SECONDS).
 *
 * Returns: %TRUE when one is open
 */
gboolean
lf_online_party_get_portal(
	LfOnlineParty  *self,
	gint           *map_x,
	gint           *map_y,
	const gchar   **place,
	const gchar   **opener
);

/**
 * lf_online_party_close_portal:
 * @self: an #LfOnlineParty
 *
 * Forgets the open portal (followed, or refused).
 */
void
lf_online_party_close_portal(LfOnlineParty *self);

/**
 * lf_online_party_set_target:
 * @self: an #LfOnlineParty
 * @account: (nullable): a member's account, %NULL to clear
 *
 * The member the player picked on the party frames (click to target).
 *
 * Returns: %TRUE when @account is a member (or %NULL)
 */
gboolean
lf_online_party_set_target(
	LfOnlineParty *self,
	const gchar   *account
);

/**
 * lf_online_party_get_target:
 * @self: an #LfOnlineParty
 *
 * Returns: (nullable): the targeted member's account
 */
const gchar *
lf_online_party_get_target(LfOnlineParty *self);

/**
 * lf_online_party_get_serial:
 * @self: an #LfOnlineParty
 *
 * Returns: a number that changes with every state the server sends
 */
guint
lf_online_party_get_serial(LfOnlineParty *self);

/**
 * LfOnlineParty::changed:
 * @party: the #LfOnlineParty
 *
 * The group's state changed (members, leader, rule, vitals, positions).
 */

/**
 * LfOnlineParty::event:
 * @party: the #LfOnlineParty
 * @kind: the #LfPartyEventKind (as an integer)
 * @account: the account it is about
 * @name: its display name
 * @text: the event's text
 * @number: the event's number
 *
 * Something happened to the group (invitations, joins, ready checks,
 * refusals).
 */

/**
 * LfOnlineParty::roll:
 * @party: the #LfOnlineParty
 * @roll: the roll id
 * @item: the item's name
 * @looter: who looted it
 * @assign: %TRUE for the master looter's assignment
 *
 * An item waits for the player's roll (or assignment).
 */

/**
 * LfOnlineParty::award:
 * @party: the #LfOnlineParty
 * @roll: the roll id (0 without a roll)
 * @item: the item's name
 * @winner: the winner's account
 * @name: the winner's display name
 * @choice: the #LfPartyRollChoice (as an integer)
 * @value: the winning roll (0 without)
 * @state: (nullable): the item's state, for the winner only
 *
 * An item found its owner.
 */

/**
 * LfOnlineParty::credit:
 * @party: the #LfOnlineParty
 * @account: who killed
 * @name: their display name
 * @mobile_id: the foe's mobile id
 * @foe: the foe's name
 *
 * A group member near the player killed a foe.
 */

G_END_DECLS

#endif /* LF_ONLINE_PARTY_H */
