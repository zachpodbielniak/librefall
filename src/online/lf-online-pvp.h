/*
 * lf-online-pvp.h - player against player: the shared rules, the PvP
 * messages and the client's view of its duels, queues and matches
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M19 unit U19.2.  PvP is the server's (#LfServerPvp): a client asks
 * (a duel, its answer, a queue for an arena or a battleground, leaving,
 * the scoreboard, the ratings) and the server answers with the player's
 * PvP state, events, the scoreboard of its match and the season's
 * ratings.  Blows between players are U17.1's world action "attack" on
 * a player's body; the server decides whether they may fight at all.
 * #LfOnlinePvp is the client's view; the game's side (the match maps,
 * the rivals' puppets, the slash commands) lives with the online
 * feature.  See docs/online/pvp.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_ONLINE_PVP_H
#define LF_ONLINE_PVP_H

#include <glib-object.h>

#include "lf-types.h"
#include "online/lf-online-client.h"

G_BEGIN_DECLS

/**
 * LF_PVP_TEAMS:
 * The sides of every match.
 */
#define LF_PVP_TEAMS (2)

/**
 * LF_PVP_MAX_TEAM:
 * The most players on one side of a match (a battleground's
 * pvp-battleground-size is at most this).
 */
#define LF_PVP_MAX_TEAM (15)

/**
 * LF_PVP_MAX_OBJECTIVES:
 * The most objectives a match map has (bases, flags, nodes, gates and
 * banners).
 */
#define LF_PVP_MAX_OBJECTIVES (16)

/**
 * LF_PVP_MAX_STANDINGS:
 * The most rows of a ratings message's season table.
 */
#define LF_PVP_MAX_STANDINGS (64)

/**
 * LF_PVP_MAX_TITLES:
 * The most titles a realm character keeps.
 */
#define LF_PVP_MAX_TITLES (32)

/**
 * LF_PVP_DUEL_ASK_SECONDS:
 * How long a duel challenge waits for its answer.
 */
#define LF_PVP_DUEL_ASK_SECONDS (30)

/**
 * LF_PVP_DUEL_COUNTDOWN_SECONDS:
 * The countdown between an accepted challenge and the first blow.
 */
#define LF_PVP_DUEL_COUNTDOWN_SECONDS (3)

/**
 * LF_PVP_ROOM_PREFIX:
 * Every match room's key starts with it ("interior:custom:pvp:MAP:ID");
 * only the match's players may enter one.
 */
#define LF_PVP_ROOM_PREFIX "interior:custom:pvp:"

/**
 * LF_PVP_INTERIOR_PREFIX:
 * The custom interior builder's prefix of the match maps (the game
 * enters "pvp:MAP:ID" with lf_world_enter_custom_interior()).
 */
#define LF_PVP_INTERIOR_PREFIX "pvp"

/**
 * LfPvpCommand:
 * @LF_PVP_COMMAND_DUEL: challenge a player (target: account or display
 *   name) in the same room to a duel
 * @LF_PVP_COMMAND_DUEL_ACCEPT: accept the challenge (target: the
 *   challenger, empty for the only one)
 * @LF_PVP_COMMAND_DUEL_DECLINE: decline the challenge (target as accept)
 * @LF_PVP_COMMAND_DUEL_FORFEIT: give up the running duel (or withdraw a
 *   challenge)
 * @LF_PVP_COMMAND_DUEL_BLOCK: number 1 refuses every challenge, 0 allows
 *   them again
 * @LF_PVP_COMMAND_QUEUE: queue for a mode (text: an #LfPvpMode nick;
 *   number 1: the player's whole party, the leader only)
 * @LF_PVP_COMMAND_LEAVE_QUEUE: leave the queue (the whole party's ticket)
 * @LF_PVP_COMMAND_LEAVE_MATCH: leave the match (a deserter while it runs)
 * @LF_PVP_COMMAND_SCOREBOARD: ask for the match's scoreboard
 * @LF_PVP_COMMAND_RATINGS: ask for the season's ratings (text: a bracket,
 *   an arena mode's nick, empty for all)
 * @LF_PVP_COMMAND_STATE: ask for the player's PvP state
 *
 * What a client asks of PvP (message "pvp", "(yssu)": command, target,
 * text, number).  Nicks are stable.
 */
typedef enum {
	LF_PVP_COMMAND_DUEL,
	LF_PVP_COMMAND_DUEL_ACCEPT,
	LF_PVP_COMMAND_DUEL_DECLINE,
	LF_PVP_COMMAND_DUEL_FORFEIT,
	LF_PVP_COMMAND_DUEL_BLOCK,
	LF_PVP_COMMAND_QUEUE,
	LF_PVP_COMMAND_LEAVE_QUEUE,
	LF_PVP_COMMAND_LEAVE_MATCH,
	LF_PVP_COMMAND_SCOREBOARD,
	LF_PVP_COMMAND_RATINGS,
	LF_PVP_COMMAND_STATE
} LfPvpCommand;

GType lf_pvp_command_get_type(void);
#define LF_TYPE_PVP_COMMAND (lf_pvp_command_get_type())

/**
 * LfPvpMode:
 * @LF_PVP_MODE_ARENA_2V2: a rated arena, two against two
 * @LF_PVP_MODE_ARENA_3V3: a rated arena, three against three
 * @LF_PVP_MODE_ARENA_5V5: a rated arena, five against five
 * @LF_PVP_MODE_CAPTURE_THE_FLAG: a battleground: carry the other side's
 *   flag to your own
 * @LF_PVP_MODE_RESOURCE_CONTROL: a battleground: hold the nodes, gather
 *   points
 * @LF_PVP_MODE_SIEGE: the Iliac Bay siege: attackers break a gate and
 *   take the keep's banner before the time runs out
 *
 * The queues.  Arenas are rated in seasons (their nick is the season's
 * bracket); battlegrounds give honour.
 */
typedef enum {
	LF_PVP_MODE_ARENA_2V2,
	LF_PVP_MODE_ARENA_3V3,
	LF_PVP_MODE_ARENA_5V5,
	LF_PVP_MODE_CAPTURE_THE_FLAG,
	LF_PVP_MODE_RESOURCE_CONTROL,
	LF_PVP_MODE_SIEGE
} LfPvpMode;

GType lf_pvp_mode_get_type(void);
#define LF_TYPE_PVP_MODE (lf_pvp_mode_get_type())

/**
 * LfPvpPhase:
 * @LF_PVP_PHASE_NONE: no match
 * @LF_PVP_PHASE_FORMING: the players make their way into the map
 * @LF_PVP_PHASE_COUNTDOWN: everyone is in; the fight starts soon
 * @LF_PVP_PHASE_RUNNING: the fight
 * @LF_PVP_PHASE_OVER: decided; the scoreboard stays a while
 *
 * Where a match stands.
 */
typedef enum {
	LF_PVP_PHASE_NONE,
	LF_PVP_PHASE_FORMING,
	LF_PVP_PHASE_COUNTDOWN,
	LF_PVP_PHASE_RUNNING,
	LF_PVP_PHASE_OVER
} LfPvpPhase;

GType lf_pvp_phase_get_type(void);
#define LF_TYPE_PVP_PHASE (lf_pvp_phase_get_type())

/**
 * LfPvpDuelPhase:
 * @LF_PVP_DUEL_NONE: no duel
 * @LF_PVP_DUEL_ASKED: the player challenged somebody
 * @LF_PVP_DUEL_CHALLENGED: somebody challenged the player
 * @LF_PVP_DUEL_COUNTDOWN: accepted; the first blow soon
 * @LF_PVP_DUEL_FIGHTING: the duel runs
 *
 * Where the player's duel stands.
 */
typedef enum {
	LF_PVP_DUEL_NONE,
	LF_PVP_DUEL_ASKED,
	LF_PVP_DUEL_CHALLENGED,
	LF_PVP_DUEL_COUNTDOWN,
	LF_PVP_DUEL_FIGHTING
} LfPvpDuelPhase;

GType lf_pvp_duel_phase_get_type(void);
#define LF_TYPE_PVP_DUEL_PHASE (lf_pvp_duel_phase_get_type())

/**
 * LfPvpObjectiveKind:
 * @LF_PVP_OBJECTIVE_BASE: a side's base (where its players stand again)
 * @LF_PVP_OBJECTIVE_FLAG: a side's flag (state: see lf_pvp_flag_state())
 * @LF_PVP_OBJECTIVE_NODE: a resource node (state: its owner, side + 1,
 *   0 for nobody)
 * @LF_PVP_OBJECTIVE_GATE: a siege gate (state: its health in percent, 0
 *   broken)
 * @LF_PVP_OBJECTIVE_BANNER: the keep's banner (state: the capture in
 *   percent)
 *
 * The things of a match map.
 */
typedef enum {
	LF_PVP_OBJECTIVE_BASE,
	LF_PVP_OBJECTIVE_FLAG,
	LF_PVP_OBJECTIVE_NODE,
	LF_PVP_OBJECTIVE_GATE,
	LF_PVP_OBJECTIVE_BANNER
} LfPvpObjectiveKind;

GType lf_pvp_objective_kind_get_type(void);
#define LF_TYPE_PVP_OBJECTIVE_KIND (lf_pvp_objective_kind_get_type())

/**
 * LF_PVP_FLAG_HOME:
 * A flag's state: at its stand.
 */
#define LF_PVP_FLAG_HOME (0u)

/**
 * LF_PVP_FLAG_CARRIED:
 * A flag's state: an enemy carries it.
 */
#define LF_PVP_FLAG_CARRIED (1u)

/**
 * LF_PVP_FLAG_DROPPED:
 * A flag's state: dropped where its carrier fell.
 */
#define LF_PVP_FLAG_DROPPED (2u)

/**
 * LfPvpEventKind:
 * @LF_PVP_EVENT_REFUSED: a request was refused (text: why)
 * @LF_PVP_EVENT_DUEL_ASKED: the player's challenge went out (name: whom)
 * @LF_PVP_EVENT_DUEL_CHALLENGED: somebody challenges the player (name)
 * @LF_PVP_EVENT_DUEL_DECLINED: a challenge was declined, withdrawn or
 *   ran out (name: the other)
 * @LF_PVP_EVENT_DUEL_START: the duel counts down (number: seconds)
 * @LF_PVP_EVENT_DUEL_WON: the player won (name: the loser; text: why)
 * @LF_PVP_EVENT_DUEL_LOST: the player lost (name: the winner; text: why)
 * @LF_PVP_EVENT_DUEL_DRAW: the duel ran out of time
 * @LF_PVP_EVENT_QUEUED: queued (text: the mode; name: who queued the
 *   party)
 * @LF_PVP_EVENT_UNQUEUED: out of the queue (text: why)
 * @LF_PVP_EVENT_MATCH_FOUND: a match was made (text: the room key;
 *   number: the side)
 * @LF_PVP_EVENT_MATCH_START: the fight starts (number: seconds counted
 *   down, 0 when it began)
 * @LF_PVP_EVENT_MATCH_OVER: decided (number: 1 won, 2 lost, 0 draw;
 *   text: why)
 * @LF_PVP_EVENT_KILLED: a player fell (name: the fallen; text: the killer)
 * @LF_PVP_EVENT_OBJECTIVE: an objective changed (name: who; text: what:
 *   "flag-taken", "flag-dropped", "flag-returned", "flag-captured",
 *   "node-taken", "gate-broken", "banner-taken"; number: the side)
 * @LF_PVP_EVENT_RATING: the player's rating moved (text: the bracket;
 *   number: the change)
 * @LF_PVP_EVENT_HONOR: honour gained (number; text: why)
 * @LF_PVP_EVENT_SEASON: a season ended and the next began (number: the
 *   new season; text: the player's reward)
 * @LF_PVP_EVENT_DESERTER: the player deserted (number: seconds before
 *   queueing again)
 * @LF_PVP_EVENT_PROTECTED: the player is protected in the wild zone
 *   (number: seconds; 0: no longer)
 * @LF_PVP_EVENT_LEFT: a player left the match (name; text: why)
 * @LF_PVP_EVENT_WILD: the player entered (number 1) or left (0) the wild
 *   zone
 *
 * Something happened in PvP (message "pvp-event", "(yssi)": kind, name,
 * text, number).
 */
typedef enum {
	LF_PVP_EVENT_REFUSED,
	LF_PVP_EVENT_DUEL_ASKED,
	LF_PVP_EVENT_DUEL_CHALLENGED,
	LF_PVP_EVENT_DUEL_DECLINED,
	LF_PVP_EVENT_DUEL_START,
	LF_PVP_EVENT_DUEL_WON,
	LF_PVP_EVENT_DUEL_LOST,
	LF_PVP_EVENT_DUEL_DRAW,
	LF_PVP_EVENT_QUEUED,
	LF_PVP_EVENT_UNQUEUED,
	LF_PVP_EVENT_MATCH_FOUND,
	LF_PVP_EVENT_MATCH_START,
	LF_PVP_EVENT_MATCH_OVER,
	LF_PVP_EVENT_KILLED,
	LF_PVP_EVENT_OBJECTIVE,
	LF_PVP_EVENT_RATING,
	LF_PVP_EVENT_HONOR,
	LF_PVP_EVENT_SEASON,
	LF_PVP_EVENT_DESERTER,
	LF_PVP_EVENT_PROTECTED,
	LF_PVP_EVENT_LEFT,
	LF_PVP_EVENT_WILD
} LfPvpEventKind;

GType lf_pvp_event_kind_get_type(void);
#define LF_TYPE_PVP_EVENT_KIND (lf_pvp_event_kind_get_type())

/**
 * LF_PVP_STATE_TYPE:
 * The payload of "pvp-state": queue mode (empty: not queued), seconds
 * queued, match id (0: none), match mode, the match room key, the
 * player's side, #LfPvpPhase, seconds left in the phase, the sides'
 * scores, the duel's other player, #LfPvpDuelPhase, the objectives
 * (#LfPvpObjectiveKind, the side it belongs to, its state, x, y, z in
 * the room's frame).
 */
#define LF_PVP_STATE_TYPE "(sutssyyuuusya(yyyddd))"

/**
 * LF_PVP_SCOREBOARD_TYPE:
 * The payload of "pvp-scoreboard": match id, mode, #LfPvpPhase, the
 * winner (0: not yet, 1 or 2: that side + 1, 3: a draw), the scores,
 * the rows (account, display name, side, kills, deaths, damage done,
 * healing done, objectives, honour gained, rating change).
 */
#define LF_PVP_SCOREBOARD_TYPE "(tsyyuua(ssyuuuuuui))"

/**
 * LF_PVP_RATINGS_TYPE:
 * The payload of "pvp-ratings": season number, the season's name, its
 * end (Unix s), the player's brackets (bracket, rating, games), the
 * season's table (bracket, display name, rating, wins, losses, draws),
 * the player's tally (honour, kills, deaths, duels won, duels lost,
 * matches won, lost, drawn) and titles.
 */
#define LF_PVP_RATINGS_TYPE "(usxa(suu)a(ssuuuu)(uuuuuuuu)as)"

/**
 * lf_pvp_mode_get_team_size:
 * @mode: an #LfPvpMode
 * @battleground_size: the realm's pvp-battleground-size
 *
 * Returns: the players on each side
 */
guint
lf_pvp_mode_get_team_size(
	LfPvpMode mode,
	guint     battleground_size
);

/**
 * lf_pvp_mode_is_arena:
 * @mode: an #LfPvpMode
 *
 * Returns: whether @mode is a rated arena
 */
gboolean
lf_pvp_mode_is_arena(LfPvpMode mode);

/**
 * lf_pvp_mode_get_map:
 * @mode: an #LfPvpMode
 *
 * Returns: the nick of the map the mode is played on ("arena",
 *   "capture-the-flag", "resource-control", "iliac-siege")
 */
const gchar *
lf_pvp_mode_get_map(LfPvpMode mode);

/**
 * lf_pvp_room_key:
 * @map: a map nick
 * @match: the match id (nonzero)
 *
 * Returns: (transfer full): the match's room key
 *   ("interior:custom:pvp:MAP:ID")
 */
gchar *
lf_pvp_room_key(
	const gchar *map,
	guint64      match
);

/**
 * lf_pvp_room_key_parse:
 * @key: (nullable): a room key
 * @out_map: (out) (optional) (transfer full): the map nick
 * @out_match: (out) (optional): the match id
 *
 * Returns: whether @key is a match room's key
 */
gboolean
lf_pvp_room_key_parse(
	const gchar  *key,
	gchar       **out_map,
	guint64      *out_match
);

/**
 * lf_pvp_flag_state:
 * @state: a flag objective's state byte
 *
 * Returns: %LF_PVP_FLAG_HOME, %LF_PVP_FLAG_CARRIED or
 *   %LF_PVP_FLAG_DROPPED
 */
guint
lf_pvp_flag_state(guint state);

/**
 * lf_pvp_validate_payload:
 * @opcode: a PvP opcode
 * @payload: its payload, of the opcode's type
 *
 * The content checks of the PvP messages (lf_online_validate() calls
 * it): enum values in range, strings within their limits, the room key
 * a match room's, at most %LF_PVP_MAX_OBJECTIVES objectives and
 * 2 * %LF_PVP_MAX_TEAM rows.
 *
 * Returns: whether the payload is acceptable
 */
gboolean
lf_pvp_validate_payload(
	guint     opcode,
	GVariant *payload
);

#define LF_TYPE_ONLINE_PVP (lf_online_pvp_get_type())
G_DECLARE_FINAL_TYPE(LfOnlinePvp, lf_online_pvp, LF, ONLINE_PVP, GObject)

/**
 * lf_online_pvp_get_for_client:
 * @client: an #LfOnlineClient
 *
 * The client's PvP view, made on first use (the client owns it).
 *
 * Returns: (transfer none): the view
 */
LfOnlinePvp *
lf_online_pvp_get_for_client(LfOnlineClient *client);

/**
 * lf_online_pvp_command:
 * @self: an #LfOnlinePvp
 * @command: an #LfPvpCommand
 * @target: (nullable): an account or display name
 * @text: (nullable): a mode, a bracket
 * @number: a number (see #LfPvpCommand)
 *
 * Sends one request; the answer comes as an event or a state.
 *
 * Returns: %FALSE when offline or the request is malformed
 */
gboolean
lf_online_pvp_command(
	LfOnlinePvp  *self,
	LfPvpCommand  command,
	const gchar  *target,
	const gchar  *text,
	guint         number
);

/**
 * lf_online_pvp_get_state:
 * @self: an #LfOnlinePvp
 *
 * Returns: (transfer full) (nullable): the last "pvp-state"
 *   (%LF_PVP_STATE_TYPE), %NULL before the first
 */
GVariant *
lf_online_pvp_get_state(LfOnlinePvp *self);

/**
 * lf_online_pvp_get_scoreboard:
 * @self: an #LfOnlinePvp
 *
 * Returns: (transfer full) (nullable): the last scoreboard
 *   (%LF_PVP_SCOREBOARD_TYPE)
 */
GVariant *
lf_online_pvp_get_scoreboard(LfOnlinePvp *self);

/**
 * lf_online_pvp_get_ratings:
 * @self: an #LfOnlinePvp
 *
 * Returns: (transfer full) (nullable): the last ratings
 *   (%LF_PVP_RATINGS_TYPE)
 */
GVariant *
lf_online_pvp_get_ratings(LfOnlinePvp *self);

/**
 * lf_online_pvp_get_queue_mode:
 * @self: an #LfOnlinePvp
 *
 * Returns: (transfer none) (nullable): the mode the player waits for
 */
const gchar *
lf_online_pvp_get_queue_mode(LfOnlinePvp *self);

/**
 * lf_online_pvp_get_match_room:
 * @self: an #LfOnlinePvp
 *
 * Returns: (transfer none) (nullable): the room key of the player's
 *   match, %NULL without one
 */
const gchar *
lf_online_pvp_get_match_room(LfOnlinePvp *self);

/**
 * lf_online_pvp_get_phase:
 * @self: an #LfOnlinePvp
 *
 * Returns: the player's match's #LfPvpPhase
 */
LfPvpPhase
lf_online_pvp_get_phase(LfOnlinePvp *self);

/**
 * lf_online_pvp_get_duel_phase:
 * @self: an #LfOnlinePvp
 *
 * Returns: the player's #LfPvpDuelPhase
 */
LfPvpDuelPhase
lf_online_pvp_get_duel_phase(LfOnlinePvp *self);

/**
 * lf_online_pvp_get_duel_opponent:
 * @self: an #LfOnlinePvp
 *
 * Returns: (transfer none) (nullable): the other player of the duel or
 *   challenge
 */
const gchar *
lf_online_pvp_get_duel_opponent(LfOnlinePvp *self);

/**
 * lf_online_pvp_get_team:
 * @self: an #LfOnlinePvp
 *
 * Returns: the player's side in its match (0 or 1)
 */
guint
lf_online_pvp_get_team(LfOnlinePvp *self);

/**
 * lf_online_pvp_get_scores:
 * @self: an #LfOnlinePvp
 * @out_first: (out): the first side's score
 * @out_second: (out): the second side's
 *
 * Returns: %TRUE when the player has a match
 */
gboolean
lf_online_pvp_get_scores(
	LfOnlinePvp *self,
	guint       *out_first,
	guint       *out_second
);

/**
 * lf_online_pvp_is_wild:
 * @self: an #LfOnlinePvp
 *
 * Returns: whether the server last said the player is in the wild zone
 */
gboolean
lf_online_pvp_is_wild(LfOnlinePvp *self);

/**
 * LfOnlinePvp::changed:
 * @pvp: the #LfOnlinePvp
 * @opcode: the message that changed the view (state, scoreboard,
 *   ratings)
 *
 * Emitted after the view changed.
 */

/**
 * LfOnlinePvp::event:
 * @pvp: the #LfOnlinePvp
 * @kind: an #LfPvpEventKind
 * @name: a player's name or empty
 * @text: the event's text
 * @number: the event's number
 *
 * Emitted for every "pvp-event".
 */

G_END_DECLS

#endif /* LF_ONLINE_PVP_H */
