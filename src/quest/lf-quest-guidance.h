/*
 * lf-quest-guidance.h - the quest log's model and the world guidance
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M8 unit U8.2 (quest log and guidance, in the style of World of
 * Warcraft's quest log, tracker and waypoint).  The simulation side,
 * headless and GPU-free: the objectives of running quests read from
 * the quest IR and the machine's run state (places, persons, items,
 * foes, clocks), the tracked quests (libregnum's LrgQuestTracker),
 * abandon and reclaim, the guidance tiers, the waypoint resolved to a
 * position in the player's space (the door, the exit, the person; a
 * path through dungeon levels), the herald's announcements, quest
 * places asked about, "repair active quests" and the save section
 * "guidance".  The presentation (the quest log window, the HUD tracker,
 * the beacon, the map marks) lives in src/ui/windows/guidance/ and the
 * game window.  See docs/quests/guidance.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_QUEST_GUIDANCE_H
#define LF_QUEST_GUIDANCE_H

#include <glib-object.h>

#include "lf-types.h"
#include "lf-enums.h"
#include "config/lf-config.h"
#include "quest/lf-quest-machine.h"
#include "quest/lf-quest-world.h"

G_BEGIN_DECLS

/**
 * LF_QUEST_GUIDANCE_SAVE_SECTION:
 *
 * The save section of the guidance (version %LF_SAVE_VERSION_GUIDANCE):
 * tracked quests in order, abandoned quests, quest places asked about,
 * the character's guidance tier and the clocks the herald announced.
 */
#define LF_QUEST_GUIDANCE_SAVE_SECTION "guidance"

/**
 * LF_QUEST_GUIDANCE_LAST_DAY:
 *
 * Game seconds left on a quest clock when the herald calls the last
 * day (one day).
 */
#define LF_QUEST_GUIDANCE_LAST_DAY (86400)

/**
 * LfQuestObjectiveKind:
 * @LF_QUEST_OBJECTIVE_GO_TO: be at a place ("pc at")
 * @LF_QUEST_OBJECTIVE_TALK_TO: click a person ("clicked npc")
 * @LF_QUEST_OBJECTIVE_DELIVER: click a person carrying an item
 *   ("toting ... and ... clicked")
 * @LF_QUEST_OBJECTIVE_FIND_ITEM: click an item where it lies ("clicked
 *   item")
 * @LF_QUEST_OBJECTIVE_GET_ITEM: carry an item ("have ... set")
 * @LF_QUEST_OBJECTIVE_DEFEAT: kill foes ("killed N"), with progress
 * @LF_QUEST_OBJECTIVE_WOUND: injure a foe ("injured")
 * @LF_QUEST_OBJECTIVE_FIND_FOE: click a foe ("clicked foe")
 * @LF_QUEST_OBJECTIVE_LEAVE_ITEM: drop an item at a place ("dropped
 *   ... at")
 * @LF_QUEST_OBJECTIVE_CLEAR_LEVEL: finish a dungeon level ("level N
 *   completed")
 *
 * What an objective asks of the player.
 */
typedef enum {
	LF_QUEST_OBJECTIVE_GO_TO,
	LF_QUEST_OBJECTIVE_TALK_TO,
	LF_QUEST_OBJECTIVE_DELIVER,
	LF_QUEST_OBJECTIVE_FIND_ITEM,
	LF_QUEST_OBJECTIVE_GET_ITEM,
	LF_QUEST_OBJECTIVE_DEFEAT,
	LF_QUEST_OBJECTIVE_WOUND,
	LF_QUEST_OBJECTIVE_FIND_FOE,
	LF_QUEST_OBJECTIVE_LEAVE_ITEM,
	LF_QUEST_OBJECTIVE_CLEAR_LEVEL
} LfQuestObjectiveKind;

GType lf_quest_objective_kind_get_type(void) G_GNUC_CONST;
#define LF_TYPE_QUEST_OBJECTIVE_KIND (lf_quest_objective_kind_get_type())

/**
 * LfQuestWaypointStep:
 * @LF_QUEST_WAYPOINT_STEP_NONE: nothing to point at (journal tier, no
 *   site known, nothing tracked)
 * @LF_QUEST_WAYPOINT_STEP_TRAVEL: the target is in another town or
 *   dungeon: the waypoint is that location (outside)
 * @LF_QUEST_WAYPOINT_STEP_EXIT: leave the building or dungeon the player
 *   is in: its exit door
 * @LF_QUEST_WAYPOINT_STEP_ENTER: enter the target's building or
 *   dungeon: its door (in this town)
 * @LF_QUEST_WAYPOINT_STEP_TARGET: the target itself, in this space (the
 *   person, the item, the foe), or the next corner of the path to it
 * @LF_QUEST_WAYPOINT_STEP_HERE: the player is at the target's site and
 *   the objective has no spot of its own (a place to be at)
 * @LF_QUEST_WAYPOINT_STEP_AREA: town tier: the target is somewhere in
 *   the location the player is in
 *
 * The next step towards an objective's target.
 */
typedef enum {
	LF_QUEST_WAYPOINT_STEP_NONE,
	LF_QUEST_WAYPOINT_STEP_TRAVEL,
	LF_QUEST_WAYPOINT_STEP_EXIT,
	LF_QUEST_WAYPOINT_STEP_ENTER,
	LF_QUEST_WAYPOINT_STEP_TARGET,
	LF_QUEST_WAYPOINT_STEP_HERE,
	LF_QUEST_WAYPOINT_STEP_AREA
} LfQuestWaypointStep;

GType lf_quest_waypoint_step_get_type(void) G_GNUC_CONST;
#define LF_TYPE_QUEST_WAYPOINT_STEP (lf_quest_waypoint_step_get_type())

/**
 * LfQuestHeraldKind:
 * @LF_QUEST_HERALD_STARTED: a quest entered the log
 * @LF_QUEST_HERALD_JOURNAL_UPDATED: a quest's journal got a step
 * @LF_QUEST_HERALD_DONE: a quest ended in success
 * @LF_QUEST_HERALD_FAILED: a quest ended in failure
 * @LF_QUEST_HERALD_LAST_DAY: a quest clock has a day or less left
 *
 * What the herald announces.
 */
typedef enum {
	LF_QUEST_HERALD_STARTED,
	LF_QUEST_HERALD_JOURNAL_UPDATED,
	LF_QUEST_HERALD_DONE,
	LF_QUEST_HERALD_FAILED,
	LF_QUEST_HERALD_LAST_DAY
} LfQuestHeraldKind;

GType lf_quest_herald_kind_get_type(void) G_GNUC_CONST;
#define LF_TYPE_QUEST_HERALD_KIND (lf_quest_herald_kind_get_type())

/**
 * LfQuestLogFilter:
 * @LF_QUEST_LOG_FILTER_ALL: every quest of the log, abandoned ones too
 * @LF_QUEST_LOG_FILTER_ACTIVE: quests not abandoned
 * @LF_QUEST_LOG_FILTER_TRACKED: tracked quests
 * @LF_QUEST_LOG_FILTER_ABANDONED: abandoned quests (to reclaim)
 *
 * Which quests the log lists.
 */
typedef enum {
	LF_QUEST_LOG_FILTER_ALL,
	LF_QUEST_LOG_FILTER_ACTIVE,
	LF_QUEST_LOG_FILTER_TRACKED,
	LF_QUEST_LOG_FILTER_ABANDONED
} LfQuestLogFilter;

GType lf_quest_log_filter_get_type(void) G_GNUC_CONST;
#define LF_TYPE_QUEST_LOG_FILTER (lf_quest_log_filter_get_type())

/**
 * LfQuestLogSort:
 * @LF_QUEST_LOG_SORT_ZONE: by zone (region), then title
 * @LF_QUEST_LOG_SORT_NAME: by title
 * @LF_QUEST_LOG_SORT_STARTED: oldest first
 * @LF_QUEST_LOG_SORT_DEADLINE: the least time left first (no deadline
 *   last)
 *
 * The order of the log.
 */
typedef enum {
	LF_QUEST_LOG_SORT_ZONE,
	LF_QUEST_LOG_SORT_NAME,
	LF_QUEST_LOG_SORT_STARTED,
	LF_QUEST_LOG_SORT_DEADLINE
} LfQuestLogSort;

GType lf_quest_log_sort_get_type(void) G_GNUC_CONST;
#define LF_TYPE_QUEST_LOG_SORT (lf_quest_log_sort_get_type())

#define LF_TYPE_QUEST_OBJECTIVE (lf_quest_objective_get_type())

/**
 * LfQuestObjective:
 * @uid: the quest run
 * @quest: the quest's name
 * @kind: what is asked
 * @task: the task the objective sets
 * @resource: the symbol of the resource it is about (the place, person,
 *   item or foe; %NULL for a level)
 * @item: (nullable): the item of a delivery or a drop
 * @target_name: (nullable): the resource's name as bound ("Lady
 *   Brisienna", "The Dirty Pit")
 * @text: the objective in words ("Speak with Lady Brisienna at The
 *   Dirty Pit")
 * @site: where it is; %LF_QUEST_SITE_NONE when no site is known
 * @count: progress (foes killed so far), -1 without
 * @total: what the progress counts to, -1 without
 * @carried: the item of a delivery or drop is carried
 *
 * One thing a running quest waits for, read from a task that is not
 * set yet (a resource condition: "clicked npc", "pc at", "killed" ...)
 * of the quest's IR and the run's state.  A boxed type.
 */
typedef struct {
	guint64               uid;
	gchar                *quest;
	LfQuestObjectiveKind  kind;
	gchar                *task;
	gchar                *resource;
	gchar                *item;
	gchar                *target_name;
	gchar                *text;
	LfQuestBinding        site;
	gint                  count;
	gint                  total;
	gboolean              carried;
} LfQuestObjective;

GType
lf_quest_objective_get_type(void) G_GNUC_CONST;

/**
 * lf_quest_objective_copy:
 * @objective: an objective
 *
 * Returns: (transfer full): a copy
 */
LfQuestObjective *
lf_quest_objective_copy(const LfQuestObjective *objective);

/**
 * lf_quest_objective_free:
 * @objective: (nullable): an objective
 */
void
lf_quest_objective_free(LfQuestObjective *objective);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfQuestObjective, lf_quest_objective_free)

/**
 * lf_quest_objectives_collect:
 * @machine: a quest machine (any #LfQuestWorld)
 * @uid: a running quest
 *
 * The objectives of a run, in task order, from the quest's IR and the
 * run's state alone: every resource condition of a task that is not
 * set (nor dropped), and every "pc at" / "have" action that waits in a
 * set task, about a resource that is bound and not hidden or destroyed;
 * a "clicked item" of an item the player carries is done and left out.
 * Sites: places as bound, persons and items where the run's last "place
 * npc / item / foe" put them (else a person's home binding), foes where
 * they were placed.  Repeated objectives (the same kind and resource)
 * are listed once.
 *
 * Returns: (transfer container) (element-type LfQuestObjective): the
 *   objectives, empty for a run that is not active
 */
GPtrArray *
lf_quest_objectives_collect(
	LfQuestMachine *machine,
	guint64         uid
);

/**
 * lf_quest_journal_without_date:
 * @journal: a journal step's text
 *
 * Returns: (transfer none): @journal past its leading date ("4 Morning
 *   Star, 3E 405: I met ..." gives "I met ..."), or @journal itself
 */
const gchar *
lf_quest_journal_without_date(const gchar *journal);

#define LF_TYPE_QUEST_WAYPOINT (lf_quest_waypoint_get_type())

/**
 * LfQuestWaypoint:
 * @uid: the quest run it leads to
 * @step: the kind of step
 * @has_position: @position is valid
 * @position: (array fixed-size=3): where to go next, engine space of the
 *   player's current space (the door, the exit, the next corner)
 * @has_target: @target is valid
 * @target: (array fixed-size=3): the final target, when it is in this
 *   space
 * @distance: from the player's feet to @position (engine units, about
 *   metres), -1 without a position
 * @label: what @position is ("The Dirty Pit", "Exit", "Daggerfall")
 * @objective: (nullable): the objective's text
 * @kind: the objective's kind
 * @map_x: the target's map pixel X, -1 when unknown
 * @map_y: the target's map pixel Y, -1 when unknown
 * @route_left: on a travel step, the map pixels the roads' route has
 *   left to the site's pixel (lf_road_network_find_route() through
 *   lf_journey_get_roads()); -1 without a route
 * @on_road: on a travel step, the step onto the next route pixel runs
 *   on a road or track
 *
 * The world guidance towards one objective.  Outside, @position is the
 * next corner of the planned walk (lf_exterior_path_plan()) to the door
 * or the target, which stays in @target; on a travel step it is the
 * centre of the next map pixel along the road network.  A boxed type.
 */
typedef struct {
	guint64               uid;
	LfQuestWaypointStep   step;
	gboolean              has_position;
	gfloat                position[3];
	gboolean              has_target;
	gfloat                target[3];
	gfloat                distance;
	gchar                *label;
	gchar                *objective;
	LfQuestObjectiveKind  kind;
	gint                  map_x;
	gint                  map_y;
	gint                  route_left;
	gboolean              on_road;
} LfQuestWaypoint;

GType
lf_quest_waypoint_get_type(void) G_GNUC_CONST;

/**
 * lf_quest_waypoint_copy:
 * @waypoint: a waypoint
 *
 * Returns: (transfer full): a copy
 */
LfQuestWaypoint *
lf_quest_waypoint_copy(const LfQuestWaypoint *waypoint);

/**
 * lf_quest_waypoint_free:
 * @waypoint: (nullable): a waypoint
 */
void
lf_quest_waypoint_free(LfQuestWaypoint *waypoint);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfQuestWaypoint, lf_quest_waypoint_free)

#define LF_TYPE_QUEST_LOG_ITEM (lf_quest_log_item_get_type())

/**
 * LfQuestLogItem:
 * @uid: the quest run
 * @quest: the quest's name
 * @title: the quest's title (its display name, else the first words of
 *   its journal, else its name)
 * @zone: the region of its current objective ("Daggerfall"), or
 *   "Elsewhere"
 * @tracked: it is tracked
 * @abandoned: it was abandoned (set aside)
 * @started: game seconds when it started
 * @deadline: game seconds left on its earliest running clock, -1 none
 * @journal: (nullable): its latest journal step
 * @objectives: (element-type LfQuestObjective): what it waits for
 *
 * One row of the quest log.  A boxed type.
 */
typedef struct {
	guint64     uid;
	gchar      *quest;
	gchar      *title;
	gchar      *zone;
	gboolean    tracked;
	gboolean    abandoned;
	guint64     started;
	gint        deadline;
	gchar      *journal;
	GPtrArray  *objectives;
} LfQuestLogItem;

GType
lf_quest_log_item_get_type(void) G_GNUC_CONST;

/**
 * lf_quest_log_item_copy:
 * @item: a log row
 *
 * Returns: (transfer full): a copy (the objectives copied too)
 */
LfQuestLogItem *
lf_quest_log_item_copy(const LfQuestLogItem *item);

/**
 * lf_quest_log_item_free:
 * @item: (nullable): a log row
 */
void
lf_quest_log_item_free(LfQuestLogItem *item);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfQuestLogItem, lf_quest_log_item_free)

#define LF_TYPE_QUEST_GUIDANCE (lf_quest_guidance_get_type())

G_DECLARE_FINAL_TYPE(LfQuestGuidance, lf_quest_guidance, LF, QUEST_GUIDANCE, GObject)

/**
 * LfQuestGuidance:
 *
 * The quest log's model over an #LfQuestMachine and, attached to a
 * session (lf_quest_guidance_attach()), the guidance in its world.
 *
 * - The log lists every active run with a journal step or an objective
 *   (the background watchers of the story stay out), with filters,
 *   orders and a search.
 * - Tracked quests are runs by uid in an #LrgQuestTracker
 *   (`quests.max-tracked`); `quests.auto-track` tracks every quest as
 *   it enters the log; the first tracked quest with a known site is the
 *   focus the waypoint follows.
 * - Abandoning sets a run aside (lf_quest_machine_set_suspended()):
 *   it leaves the tracker and the active list, nothing of it runs, its
 *   deadlines keep counting; reclaiming resumes it.  Story quests
 *   (lf_main_quest_is_protected_quest()) and quests a handler of
 *   %LF_HOOK_QUEST_ABANDONED denies stay.
 * - The tier (`quests.guidance`, or the character's own) decides what
 *   the waypoint and the marks may show.
 * - The herald (#LfQuestGuidance::herald, %LF_HOOK_QUEST_HERALD)
 *   announces quests entering the log, journal steps, the end and the
 *   last day of a clock.
 */

/**
 * LfQuestGuidance::herald:
 * @guidance: the guidance
 * @uid: the quest run
 * @kind: the #LfQuestHeraldKind
 * @text: the announcement ("Journal updated: The Tavern Test")
 *
 * Emitted after %LF_HOOK_QUEST_HERALD was not consumed.
 */

/**
 * LfQuestGuidance::changed:
 * @guidance: the guidance
 *
 * The log changed: a quest tracked, abandoned, reclaimed, started or
 * ended, a journal step, the tier.
 */

/**
 * lf_quest_guidance_new:
 * @machine: the quest machine (held weakly)
 * @config: (nullable): the configuration (`quests.*`); %NULL: the
 *   defaults
 *
 * A guidance without a session: objectives, the log, tracking, abandon
 * and reclaim, the herald and the save state work; waypoints have no
 * positions (lf_quest_guidance_get_waypoint() gives the site only).
 *
 * Returns: (transfer full): the guidance
 */
LfQuestGuidance *
lf_quest_guidance_new(
	LfQuestMachine *machine,
	LfConfig       *config
);

/**
 * lf_quest_guidance_attach:
 * @session: a session with a quest machine
 *
 * The session's guidance, created on the first call (object data of
 * the session): its save section, its hooks (new game, load, topics
 * asked, the town entered, each update) and its machine.
 *
 * Returns: (transfer none) (nullable): the guidance, %NULL without a
 *   quest machine
 */
LfQuestGuidance *
lf_quest_guidance_attach(LfSession *session);

/**
 * lf_quest_guidance_get_for_session:
 * @session: a session
 *
 * Returns: (transfer none) (nullable): the guidance
 *   lf_quest_guidance_attach() made
 */
LfQuestGuidance *
lf_quest_guidance_get_for_session(LfSession *session);

/**
 * lf_quest_guidance_get_machine:
 * @self: an #LfQuestGuidance
 *
 * Returns: (transfer none) (nullable): the machine
 */
LfQuestMachine *
lf_quest_guidance_get_machine(LfQuestGuidance *self);

/* --- tier --- */

/**
 * lf_quest_guidance_get_tier:
 * @self: an #LfQuestGuidance
 *
 * Returns: the tier in force: the character's own, else `quests.guidance`
 */
LfQuestGuidanceTier
lf_quest_guidance_get_tier(LfQuestGuidance *self);

/**
 * lf_quest_guidance_set_character_tier:
 * @self: an #LfQuestGuidance
 * @tier: an #LfQuestGuidanceTier, or -1 to follow `quests.guidance`
 *
 * The character's own tier (saved with the character).
 */
void
lf_quest_guidance_set_character_tier(
	LfQuestGuidance *self,
	gint             tier
);

/**
 * lf_quest_guidance_get_character_tier:
 * @self: an #LfQuestGuidance
 *
 * Returns: the character's own tier, -1 when it follows the option
 */
gint
lf_quest_guidance_get_character_tier(LfQuestGuidance *self);

/* --- objectives and the log --- */

/**
 * lf_quest_guidance_get_objectives:
 * @self: an #LfQuestGuidance
 * @uid: a quest run
 *
 * lf_quest_objectives_collect(), with the sites the session's quest
 * world knows better (where it put a person, an item, a foe).
 *
 * Returns: (transfer container) (element-type LfQuestObjective): the
 *   objectives
 */
GPtrArray *
lf_quest_guidance_get_objectives(
	LfQuestGuidance *self,
	guint64          uid
);

/**
 * lf_quest_guidance_get_log_item:
 * @self: an #LfQuestGuidance
 * @uid: a quest run
 *
 * Returns: (transfer full) (nullable): the run's log row, %NULL when it
 *   is not in the log
 */
LfQuestLogItem *
lf_quest_guidance_get_log_item(
	LfQuestGuidance *self,
	guint64          uid
);

/**
 * lf_quest_guidance_list:
 * @self: an #LfQuestGuidance
 * @filter: which quests
 * @sort: the order
 * @search: (nullable): words every one of which must occur (any case)
 *   in the title, the zone, the journal or an objective; %NULL or ""
 *   matches all
 *
 * Returns: (transfer container) (element-type LfQuestLogItem): the rows
 */
GPtrArray *
lf_quest_guidance_list(
	LfQuestGuidance  *self,
	LfQuestLogFilter  filter,
	LfQuestLogSort    sort,
	const gchar      *search
);

/* --- tracking --- */

/**
 * lf_quest_guidance_set_tracked:
 * @self: an #LfQuestGuidance
 * @uid: a quest run in the log
 * @tracked: whether to track it
 *
 * Emits %LF_HOOK_QUEST_TRACKED (attached) when the set changed.
 *
 * Returns: %TRUE when the set changed (%FALSE for a quest not in the
 *   log, an abandoned one, or a full tracker)
 */
gboolean
lf_quest_guidance_set_tracked(
	LfQuestGuidance *self,
	guint64          uid,
	gboolean         tracked
);

/**
 * lf_quest_guidance_is_tracked:
 * @self: an #LfQuestGuidance
 * @uid: a quest run
 *
 * Returns: %TRUE when tracked
 */
gboolean
lf_quest_guidance_is_tracked(
	LfQuestGuidance *self,
	guint64          uid
);

/**
 * lf_quest_guidance_get_tracked:
 * @self: an #LfQuestGuidance
 * @n_tracked: (out): the count
 *
 * Returns: (transfer full) (array length=n_tracked): the tracked runs
 *   in order (the first is followed)
 */
guint64 *
lf_quest_guidance_get_tracked(
	LfQuestGuidance *self,
	guint           *n_tracked
);

/**
 * lf_quest_guidance_set_focus:
 * @self: an #LfQuestGuidance
 * @uid: a quest run in the log
 *
 * Tracks @uid (when it is not) and makes it the first tracked quest:
 * the one the waypoint follows.
 *
 * Returns: %TRUE when @uid is now the focus
 */
gboolean
lf_quest_guidance_set_focus(
	LfQuestGuidance *self,
	guint64          uid
);

/* --- abandon and reclaim --- */

/**
 * lf_quest_guidance_abandon:
 * @self: an #LfQuestGuidance
 * @uid: a quest run in the log
 * @error: return location for a #GError
 *
 * Sets the run aside: untracked, suspended in the machine, listed only
 * under %LF_QUEST_LOG_FILTER_ABANDONED.  %LF_ERROR_NOT_FOUND for a run
 * not in the log, %LF_ERROR_NOT_ALLOWED for a story quest, one already
 * abandoned, or one a handler of %LF_HOOK_QUEST_ABANDONED denied.
 *
 * Returns: %TRUE when abandoned
 */
gboolean
lf_quest_guidance_abandon(
	LfQuestGuidance  *self,
	guint64           uid,
	GError          **error
);

/**
 * lf_quest_guidance_reclaim:
 * @self: an #LfQuestGuidance
 * @uid: an abandoned run
 * @error: return location for a #GError
 *
 * Resumes the run and lists it again (tracked with
 * `quests.auto-track`).  A clock that ran out meanwhile fires on its
 * next tick.  %LF_ERROR_NOT_FOUND when @uid was not abandoned or has
 * ended, %LF_ERROR_NOT_ALLOWED when a handler denied it.
 *
 * Returns: %TRUE when reclaimed
 */
gboolean
lf_quest_guidance_reclaim(
	LfQuestGuidance  *self,
	guint64           uid,
	GError          **error
);

/**
 * lf_quest_guidance_is_abandoned:
 * @self: an #LfQuestGuidance
 * @uid: a quest run
 *
 * Returns: %TRUE when abandoned
 */
gboolean
lf_quest_guidance_is_abandoned(
	LfQuestGuidance *self,
	guint64          uid
);

/* --- the waypoint --- */

/**
 * lf_quest_guidance_get_focus:
 * @self: an #LfQuestGuidance
 *
 * Returns: the run the waypoint follows: the first tracked quest with
 *   an objective that has a site; 0 when there is none
 */
guint64
lf_quest_guidance_get_focus(LfQuestGuidance *self);

/**
 * lf_quest_guidance_get_waypoint:
 * @self: an #LfQuestGuidance
 * @uid: a quest run, 0 for the focus
 *
 * The next step towards the objective chosen for @uid
 * (lf_quest_guidance_set_objective()), else the nearest objective with a
 * site (the first when none has one), as
 * the tier allows: at the journal tier always %LF_QUEST_WAYPOINT_STEP_NONE;
 * at the town tier the location (travel, the exit, then the area); at
 * the exact tier the door of the building or dungeon, the exit of the
 * one the player is in, the person, item or foe in the space (the next
 * corner of the walk grid's path through doors and levels).  Positions
 * need an attached session.
 *
 * Returns: (transfer full) (nullable): the waypoint, %NULL when @uid
 *   (or the focus) has no objective
 */
LfQuestWaypoint *
lf_quest_guidance_get_waypoint(
	LfQuestGuidance *self,
	guint64          uid
);

/**
 * lf_quest_guidance_set_objective:
 * @self: an #LfQuestGuidance
 * @uid: a quest run
 * @text: (nullable): the text of one of its objectives, %NULL to forget
 *
 * M24: the objective the player chose to play next in the run: while it
 * is an objective of the run with a site, lf_quest_guidance_get_waypoint()
 * leads to it rather than to the nearest one (the brain picks the quest's
 * work before the return to its questor).  Not saved.
 */
void
lf_quest_guidance_set_objective(
	LfQuestGuidance *self,
	guint64          uid,
	const gchar     *text
);

/**
 * lf_quest_guidance_get_objective:
 * @self: an #LfQuestGuidance
 * @uid: a quest run
 *
 * Returns: (transfer none) (nullable): the objective chosen for @uid
 */
const gchar *
lf_quest_guidance_get_objective(
	LfQuestGuidance *self,
	guint64          uid
);

/**
 * lf_quest_guidance_get_map_marks:
 * @self: an #LfQuestGuidance
 *
 * The objectives of the tracked quests whose sites the tier lets the
 * maps and compass show (none at the journal tier), for the travel map
 * (their map pixels), the town map and the compass.
 *
 * Returns: (transfer container) (element-type LfQuestObjective): the
 *   marks
 */
GPtrArray *
lf_quest_guidance_get_map_marks(LfQuestGuidance *self);

/**
 * lf_quest_guidance_get_space_targets:
 * @self: an #LfQuestGuidance
 * @n_floats: (out): the number of floats
 *
 * At the exact tier, the targets of the tracked quests that stand in
 * the player's current space (the persons, items and foes the
 * waypoints lead to), for the dungeon and interior automap.
 *
 * Returns: (transfer full) (array length=n_floats): engine positions,
 *   three floats each
 */
gfloat *
lf_quest_guidance_get_space_targets(
	LfQuestGuidance *self,
	guint           *n_floats
);

/**
 * lf_quest_guidance_get_building_marks:
 * @self: an #LfQuestGuidance
 * @region: a region index
 * @location: a location index of the region
 *
 * The town map's quest buildings in a location: the buildings of quest
 * places the player asked about (at any tier: "always marked when
 * asked") and, at the exact tier, the sites of tracked objectives.
 *
 * Returns: (transfer full) (element-type gint): building keys
 *   (lf_building_directory_make_key())
 */
GArray *
lf_quest_guidance_get_building_marks(
	LfQuestGuidance *self,
	gint             region,
	gint             location
);

/* --- places asked about --- */

/**
 * lf_quest_guidance_mark_asked:
 * @self: an #LfQuestGuidance
 * @uid: a quest run
 * @resource: a Place (or Person) resource of the run
 *
 * The player asked where the resource is (%LF_HOOK_TOPIC_ASKED does it
 * when attached): its building is marked on the town map from now on,
 * in its own town, whatever the tier, and discovered there.
 *
 * Returns: %TRUE when newly marked
 */
gboolean
lf_quest_guidance_mark_asked(
	LfQuestGuidance *self,
	guint64          uid,
	guint            resource
);

/**
 * lf_quest_guidance_is_asked:
 * @self: an #LfQuestGuidance
 * @uid: a quest run
 * @resource: a resource
 *
 * Returns: %TRUE when the player asked about it
 */
gboolean
lf_quest_guidance_is_asked(
	LfQuestGuidance *self,
	guint64          uid,
	guint            resource
);

/* --- upkeep --- */

/**
 * lf_quest_guidance_update:
 * @self: an #LfQuestGuidance
 *
 * Calls the last day of every running clock that crossed
 * %LF_QUEST_GUIDANCE_LAST_DAY (once per clock) and keeps the tracker to
 * runs that still exist.  Attached, every session update calls it.
 */
void
lf_quest_guidance_update(LfQuestGuidance *self);

/**
 * lf_quest_guidance_repair:
 * @self: an #LfQuestGuidance
 *
 * "Repair active quests": abandoned runs are suspended again and runs
 * suspended without being abandoned resume; tracked uids of runs that
 * left the log are dropped; attached, the quest world restores what
 * the runs need (foes short of their kills spawned again at the
 * player's site, quest items the player lost given again, quest
 * persons back in place).
 *
 * Returns: how many things were put right
 */
guint
lf_quest_guidance_repair(LfQuestGuidance *self);

/**
 * lf_quest_guidance_reset:
 * @self: an #LfQuestGuidance
 *
 * Forgets everything (a new game; %LF_HOOK_NEW_GAME does it attached).
 */
void
lf_quest_guidance_reset(LfQuestGuidance *self);

/* --- persistence --- */

/**
 * lf_quest_guidance_save_state:
 * @self: an #LfQuestGuidance
 *
 * Returns: (transfer floating): the "guidance" section (a{sv}:
 *   "version" u, "tracked" at, "abandoned" at, "asked" a(tu), "tier" i,
 *   "heralded" a(tu), "reached" a(tu))
 */
GVariant *
lf_quest_guidance_save_state(LfQuestGuidance *self);

/**
 * lf_quest_guidance_restore_state:
 * @self: an #LfQuestGuidance
 * @state: what lf_quest_guidance_save_state() wrote
 * @error: return location for a #GError
 *
 * Staged: a state of another type or a tier out of range is
 * %LF_ERROR_INVALID_DATA and changes nothing.  Abandoned runs are
 * suspended again (now, and after the load's other sections, at
 * %LF_HOOK_LOAD).
 *
 * Returns: %TRUE on success
 */
gboolean
lf_quest_guidance_restore_state(
	LfQuestGuidance  *self,
	GVariant         *state,
	GError          **error
);

G_END_DECLS

#endif /* LF_QUEST_GUIDANCE_H */
