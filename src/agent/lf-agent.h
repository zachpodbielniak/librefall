/*
 * lf-agent.h - the player on autopilot: walking, waypoints, fights, loot, "play itself"
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M8 unit U8.7.  #LfAgent drives the session's player the way a player
 * would (look, walk, run, open doors, swing, take loot): it never
 * teleports.  One goal runs at a time and is advanced every tick
 * (%LF_HOOK_PRE_UPDATE), so a windowed game and a headless session with a
 * fixed step run it alike.  Scripts reach it as lf.agent.* (blocking
 * inside Lua tasks) and hand the game over to a script with "play
 * itself" (lf.player.play_itself()): any input action the player presses
 * stops the agent and the script and gives control back.  See
 * docs/mods/agent.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_AGENT_H
#define LF_AGENT_H

#include <glib-object.h>

#include "lf-types.h"
#include "session/lf-session.h"

G_BEGIN_DECLS

/**
 * LF_AGENT_DEFAULT_TIMEOUT:
 *
 * Seconds of game time a goal may take before it fails, when the
 * caller gives none.
 */
#define LF_AGENT_DEFAULT_TIMEOUT (180.0)

/**
 * LF_AGENT_FIGHT_RADIUS:
 *
 * Metres around the player lf_agent_fight() looks for foes in by
 * default.
 */
#define LF_AGENT_FIGHT_RADIUS (14.0f)

/**
 * LF_AGENT_LOOT_RADIUS:
 *
 * Metres around the player lf_agent_loot() looks for bodies and
 * treasure in by default.
 */
#define LF_AGENT_LOOT_RADIUS (12.0f)

/**
 * LfAgentGoal:
 * @LF_AGENT_GOAL_NONE: nothing (idle)
 * @LF_AGENT_GOAL_POINT: walk to a point
 * @LF_AGENT_GOAL_WAYPOINT: follow a quest's guidance waypoint
 * @LF_AGENT_GOAL_FIGHT: fight the foes nearby until none is left
 * @LF_AGENT_GOAL_LOOT: take everything from the bodies and treasure
 *   nearby
 * @LF_AGENT_GOAL_EXIT: leave the dungeon or building
 * @LF_AGENT_GOAL_TOWN: leave the dungeon or building, then walk to the
 *   middle of the location outside
 *
 * What the agent is doing; the nicks are what lf.agent.goal() returns.
 */
typedef enum {
	LF_AGENT_GOAL_NONE,
	LF_AGENT_GOAL_POINT,
	LF_AGENT_GOAL_WAYPOINT,
	LF_AGENT_GOAL_FIGHT,
	LF_AGENT_GOAL_LOOT,
	LF_AGENT_GOAL_EXIT,
	LF_AGENT_GOAL_TOWN
} LfAgentGoal;

GType lf_agent_goal_get_type(void) G_GNUC_CONST;
#define LF_TYPE_AGENT_GOAL (lf_agent_goal_get_type())

/**
 * LfAgentStatus:
 * @LF_AGENT_STATUS_IDLE: no goal was given yet
 * @LF_AGENT_STATUS_RUNNING: the goal is being worked on
 * @LF_AGENT_STATUS_DONE: the goal was reached
 * @LF_AGENT_STATUS_FAILED: the goal cannot be reached (see
 *   lf_agent_get_message())
 * @LF_AGENT_STATUS_CANCELLED: lf_agent_stop(), another goal, the
 *   player's input or the end of "play itself" stopped it
 *
 * How the last goal went; the nicks are what lf.agent.status() returns.
 */
typedef enum {
	LF_AGENT_STATUS_IDLE,
	LF_AGENT_STATUS_RUNNING,
	LF_AGENT_STATUS_DONE,
	LF_AGENT_STATUS_FAILED,
	LF_AGENT_STATUS_CANCELLED
} LfAgentStatus;

GType lf_agent_status_get_type(void) G_GNUC_CONST;
#define LF_TYPE_AGENT_STATUS (lf_agent_status_get_type())

/**
 * LfAgentTravel:
 * @LF_AGENT_TRAVEL_STOP: a travel step ends the goal as done with the
 *   message "travel: <place>" (the script chooses how to go; default).
 *   A known map pixel is appended as " @x,y"
 * @LF_AGENT_TRAVEL_WALK: the agent walks the road network's route a map
 *   pixel at a time
 * @LF_AGENT_TRAVEL_FAST: the agent starts an accelerated journey
 *   (#LfJourney) to the waypoint's pixel and waits for it; walks when
 *   the journey is refused or keeps stopping
 *
 * What the agent does on a waypoint step that leads across the map; the
 * nicks are what lf.agent.travel_mode() takes.  Values are append-only.
 */
typedef enum {
	LF_AGENT_TRAVEL_STOP,
	LF_AGENT_TRAVEL_WALK,
	LF_AGENT_TRAVEL_FAST
} LfAgentTravel;

GType lf_agent_travel_get_type(void) G_GNUC_CONST;
#define LF_TYPE_AGENT_TRAVEL (lf_agent_travel_get_type())

#define LF_TYPE_AGENT (lf_agent_get_type())

G_DECLARE_FINAL_TYPE(LfAgent, lf_agent, LF, AGENT, GObject)

/**
 * lf_agent_ensure_for_session:
 * @session: a session
 *
 * The session's agent, created on first use (object data of @session,
 * dropped with it).
 *
 * Returns: (transfer none): the agent
 */
LfAgent *
lf_agent_ensure_for_session(LfSession *session);

/**
 * lf_agent_get_for_session:
 * @session: a session
 *
 * Returns: (transfer none) (nullable): the session's agent when one was
 *   created
 */
LfAgent *
lf_agent_get_for_session(LfSession *session);

/**
 * lf_agent_get_goal:
 * @self: an #LfAgent
 *
 * Returns: the goal being worked on, or the last one
 */
LfAgentGoal
lf_agent_get_goal(LfAgent *self);

/**
 * lf_agent_get_status:
 * @self: an #LfAgent
 *
 * Returns: how the goal goes or went
 */
LfAgentStatus
lf_agent_get_status(LfAgent *self);

/**
 * lf_agent_is_busy:
 * @self: an #LfAgent
 *
 * Returns: %TRUE while a goal runs
 */
gboolean
lf_agent_is_busy(LfAgent *self);

/**
 * lf_agent_get_message:
 * @self: an #LfAgent
 *
 * Returns: (transfer none) (nullable): why the last goal failed or how
 *   it ended ("travel: Daggerfall @207,213" when a waypoint leads across
 *   the map; the pixel is how a title that is not a location is travelled)
 */
const gchar *
lf_agent_get_message(LfAgent *self);

/**
 * lf_agent_set_running:
 * @self: an #LfAgent
 * @run: run instead of walking
 *
 * Whether the agent runs while it goes somewhere (default %TRUE; fights
 * always run to the foe).
 */
void
lf_agent_set_running(
	LfAgent  *self,
	gboolean  run
);

/**
 * lf_agent_set_travel:
 * @self: an #LfAgent
 * @travel: what a travel step does
 *
 * Sets what a waypoint step across the map does (default
 * %LF_AGENT_TRAVEL_STOP).
 */
void
lf_agent_set_travel(
	LfAgent       *self,
	LfAgentTravel  travel
);

/**
 * lf_agent_get_travel:
 * @self: an #LfAgent
 *
 * Returns: what a travel step does
 */
LfAgentTravel
lf_agent_get_travel(LfAgent *self);

/**
 * lf_agent_set_flight:
 * @self: an #LfAgent
 * @flight: %TRUE when the player may fly
 * @spell: (nullable): the spell the agent casts to fly (a spellbook
 *   name; %NULL for "Levitate")
 *
 * M24: with flight on, a goal the dungeon's floors, leaps, falls and
 * mechanisms do not reach is flown to: the agent casts @spell itself
 * (the player's own cast, its spell points), flies a route through the
 * space's collision (lf_flight_path_find()) and walks on from where it
 * lands.  The caller turns it on when the player carries a way to fly.
 */
void
lf_agent_set_flight(
	LfAgent     *self,
	gboolean     flight,
	const gchar *spell
);

/**
 * lf_agent_set_timeout:
 * @self: an #LfAgent
 * @seconds: game seconds the next goals may take, 0 for
 *   %LF_AGENT_DEFAULT_TIMEOUT
 */
void
lf_agent_set_timeout(
	LfAgent *self,
	gdouble  seconds
);

/**
 * lf_agent_goto:
 * @self: an #LfAgent
 * @point: (array fixed-size=3): engine-space feet position
 * @tolerance: arrival distance in metres (flat), > 0
 * @error: return location for a #GError
 *
 * Walks to @point: inside along the walk grid's path (opening the doors
 * on the way), outside along lf_exterior_path_plan()'s path (the straight
 * line when it is clear) with obstacle avoidance (rays ahead; blocked,
 * it turns to the freest side).  A goal already running is
 * cancelled.
 *
 * Returns: %FALSE with %LF_ERROR_UNSUPPORTED before the session has a
 *   world, or %LF_ERROR_INVALID_DATA for a bad point
 */
gboolean
lf_agent_goto(
	LfAgent       *self,
	const gfloat  *point,
	gfloat         tolerance,
	GError       **error
);

/**
 * lf_agent_goto_waypoint:
 * @self: an #LfAgent
 * @uid: a quest run, 0 for the guidance's focus
 * @error: return location for a #GError
 *
 * Follows the quest guidance's waypoint (#LfQuestGuidance): the exit
 * and the doors it names are opened and gone through, the target is
 * walked up to along the exterior planner's path.  Done when the
 * waypoint says the player is there (or at its target).  A waypoint
 * that leads across the map (%LF_QUEST_WAYPOINT_STEP_TRAVEL) is walked
 * or travelled fast by lf_agent_set_travel(); with the default
 * %LF_AGENT_TRAVEL_STOP, and for %LF_QUEST_WAYPOINT_STEP_AREA, the walk
 * ends as done with the message "travel: <place>" ("travel: <place> @x,y"
 * when the site's map pixel is known).
 *
 * Returns: %FALSE with %LF_ERROR_UNSUPPORTED without guidance
 */
gboolean
lf_agent_goto_waypoint(
	LfAgent  *self,
	guint64   uid,
	GError  **error
);

/**
 * lf_agent_fight:
 * @self: an #LfAgent
 * @radius: metres around the player, 0 for %LF_AGENT_FIGHT_RADIUS
 * @error: return location for a #GError
 *
 * Fights the hostile foes within @radius, nearest first: runs to each,
 * faces it and swings (the directions in turn) until it dies.  Done
 * when none is left.
 *
 * Returns: %FALSE with %LF_ERROR_UNSUPPORTED before the session has a
 *   player and melee
 */
gboolean
lf_agent_fight(
	LfAgent  *self,
	gfloat    radius,
	GError  **error
);

/**
 * lf_agent_loot:
 * @self: an #LfAgent
 * @radius: metres around the player, 0 for %LF_AGENT_LOOT_RADIUS
 * @error: return location for a #GError
 *
 * Walks to every body and treasure pile within @radius that still holds
 * something (not shop shelves or house furniture: taking those is a
 * crime) and takes everything (lf_loot_system_take_all()).  Done when
 * none is left; lf_agent_get_looted() counts the stacks.
 *
 * Returns: %FALSE with %LF_ERROR_UNSUPPORTED without a loot system
 */
gboolean
lf_agent_loot(
	LfAgent  *self,
	gfloat    radius,
	GError  **error
);

/**
 * lf_agent_exit:
 * @self: an #LfAgent
 * @to_town: also walk to the middle of the location outside
 * @error: return location for a #GError
 *
 * Leaves the dungeon (towards its exit door) or building (its door)
 * along the walk grid and goes through.  Done once outside (and, with
 * @to_town, at the location's middle; in the wilderness at once).
 *
 * Returns: %FALSE with %LF_ERROR_UNSUPPORTED before the session has a
 *   world
 */
gboolean
lf_agent_exit(
	LfAgent   *self,
	gboolean   to_town,
	GError   **error
);

/**
 * lf_agent_stop:
 * @self: an #LfAgent
 *
 * Cancels the running goal (status %LF_AGENT_STATUS_CANCELLED) and lets
 * go of the player's movement.
 */
void
lf_agent_stop(LfAgent *self);

/**
 * lf_agent_get_looted:
 * @self: an #LfAgent
 *
 * Returns: stacks lf_agent_loot() took since the agent was created
 */
guint
lf_agent_get_looted(LfAgent *self);

/**
 * lf_agent_get_kills:
 * @self: an #LfAgent
 *
 * Returns: foes lf_agent_fight() saw die since the agent was created
 */
guint
lf_agent_get_kills(LfAgent *self);

/**
 * lf_agent_begin_autoplay:
 * @self: an #LfAgent
 * @owner: (nullable): the script that plays (its owner tag)
 * @task_id: the script task that plays (0 for none): cancelled when the
 *   player takes over, and its end ends "play itself"
 *
 * "Play itself": the game is the script's until the player presses any
 * input action (%LF_HOOK_INPUT_ACTION), which ends it with reason
 * "input".  %LF_HOOK_AUTOPLAY_CHANGED and #LfAgent::autoplay-changed
 * report both edges.  Starting again replaces the previous task.
 */
void
lf_agent_begin_autoplay(
	LfAgent     *self,
	const gchar *owner,
	guint        task_id
);

/**
 * lf_agent_end_autoplay:
 * @self: an #LfAgent
 * @reason: why ("input", "stopped", "finished")
 *
 * Gives the game back: the agent stops, the playing task is cancelled
 * (unless it finished), the latched movement is dropped.  Does nothing
 * when "play itself" is off.
 */
void
lf_agent_end_autoplay(
	LfAgent     *self,
	const gchar *reason
);

/**
 * lf_agent_is_autoplay:
 * @self: an #LfAgent
 *
 * Returns: %TRUE while "play itself" is on
 */
gboolean
lf_agent_is_autoplay(LfAgent *self);

/**
 * lf_agent_get_autoplay_task:
 * @self: an #LfAgent
 *
 * Returns: the playing task's id, 0 without one
 */
guint
lf_agent_get_autoplay_task(LfAgent *self);

/**
 * lf_agent_get_autoplay_owner:
 * @self: an #LfAgent
 *
 * Returns: (transfer none) (nullable): the playing script's owner tag
 */
const gchar *
lf_agent_get_autoplay_owner(LfAgent *self);

G_END_DECLS

#endif /* LF_AGENT_H */
