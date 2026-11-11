/*
 * lf-quest-guidance.c - the quest log's model and the world guidance
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M8 unit U8.2.  Our own design after World of Warcraft's quest log,
 * tracker and waypoint (no code of it; Daggerfall Unity has no quest
 * tracker).  Four parts:
 *
 *   objectives   lf_quest_objectives_collect(): the quest IR's resource
 *                conditions and waiting actions, read against the run's
 *                state through lf-quest-machine-private.h, worded here;
 *   the log      rows of the active runs that have a journal step or an
 *                objective, filters, orders and the search;
 *   tracking     an LrgQuestTracker of decimal uids, abandon / reclaim
 *                through lf_quest_machine_set_suspended(), the herald;
 *   the world    attached to a session: the waypoint's next step (the
 *                exit, the door, the person, a corner of the walk grid's
 *                path), the marks for the maps, places asked about,
 *                "repair active quests" and the save section.
 *
 * M13 (U13.2): objective sources (#LfQuestObjectiveSource) add runs of
 * their own under uids from LF_QUEST_OBJECTIVE_SOURCE_UID_BASE; every
 * part above asks source_for() first and serves a source's runs from
 * its log rows and targets.
 */

#include "librefall.h"
#include "quest/lf-quest-machine-private.h"
#include "quest/lf-quest-session-world-private.h"
#include "save/lf-save-migrations-private.h"

#include <libregnum.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#define GUIDANCE_DATA_KEY    "lf-quest-guidance"
#define GUIDANCE_HOOK_OWNER  "quest-guidance"
#define GUIDANCE_STATE_VERSION (1u)

/* a path corner closer than this is passed already (engine units) */
#define PATH_CORNER_REACHED  (1.0f)
/* a cached path is kept while the walker stays this close to its start */
#define PATH_CACHE_SLACK     (1.0f)
/* ... and the goal does not move further than this */
#define PATH_GOAL_SLACK      (0.5f)

/* a path goal off the walk grid is reached from the floor within this radius */
#define PATH_NEAR_RADIUS (2.5f)

/* outside: a planned path is kept while the walker stays this close to it,
 * for at most EXT_PATH_AGE_US, and a goal this near is walked at straight */
#define EXT_PATH_STRAY   (5.0f)
#define EXT_PATH_AGE_US  (30 * G_USEC_PER_SEC)
#define EXT_PATH_NEAR    (3.0f)
#define EXT_CORNER_REACHED (1.4f)
/* ... and re-planned when its next corner is this far over the walker's
 * head (the walker fell or stepped off the plan's level: a plan kept by
 * flat distance would point up at a landing it stands under) */
#define EXT_CORNER_ABOVE   (2.5f)
/* ... at most this often (a goal no plan brings nearer stays where it is) */
#define EXT_PATH_REPLAN_US (G_USEC_PER_SEC)

/* the title made from a journal step stops here */
#define TITLE_MAX_CHARS      (40)

G_DEFINE_ENUM_TYPE(LfQuestObjectiveKind, lf_quest_objective_kind,
	G_DEFINE_ENUM_VALUE(LF_QUEST_OBJECTIVE_GO_TO, "go-to"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_OBJECTIVE_TALK_TO, "talk-to"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_OBJECTIVE_DELIVER, "deliver"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_OBJECTIVE_FIND_ITEM, "find-item"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_OBJECTIVE_GET_ITEM, "get-item"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_OBJECTIVE_DEFEAT, "defeat"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_OBJECTIVE_WOUND, "wound"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_OBJECTIVE_FIND_FOE, "find-foe"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_OBJECTIVE_LEAVE_ITEM, "leave-item"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_OBJECTIVE_CLEAR_LEVEL, "clear-level"))

G_DEFINE_ENUM_TYPE(LfQuestWaypointStep, lf_quest_waypoint_step,
	G_DEFINE_ENUM_VALUE(LF_QUEST_WAYPOINT_STEP_NONE, "none"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_WAYPOINT_STEP_TRAVEL, "travel"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_WAYPOINT_STEP_EXIT, "exit"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_WAYPOINT_STEP_ENTER, "enter"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_WAYPOINT_STEP_TARGET, "target"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_WAYPOINT_STEP_HERE, "here"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_WAYPOINT_STEP_AREA, "area"))

G_DEFINE_ENUM_TYPE(LfQuestHeraldKind, lf_quest_herald_kind,
	G_DEFINE_ENUM_VALUE(LF_QUEST_HERALD_STARTED, "started"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_HERALD_JOURNAL_UPDATED, "journal-updated"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_HERALD_DONE, "done"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_HERALD_FAILED, "failed"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_HERALD_LAST_DAY, "last-day"))

G_DEFINE_ENUM_TYPE(LfQuestLogFilter, lf_quest_log_filter,
	G_DEFINE_ENUM_VALUE(LF_QUEST_LOG_FILTER_ALL, "all"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_LOG_FILTER_ACTIVE, "active"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_LOG_FILTER_TRACKED, "tracked"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_LOG_FILTER_ABANDONED, "abandoned"))

G_DEFINE_ENUM_TYPE(LfQuestLogSort, lf_quest_log_sort,
	G_DEFINE_ENUM_VALUE(LF_QUEST_LOG_SORT_ZONE, "zone"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_LOG_SORT_NAME, "name"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_LOG_SORT_STARTED, "started"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_LOG_SORT_DEADLINE, "deadline"))

/* ------------------------------------------------------------------ */
/* boxed records                                                       */
/* ------------------------------------------------------------------ */

/* a deep copy of a binding into @dst (which holds nothing) */
static void
binding_copy_into(
	LfQuestBinding       *dst,
	const LfQuestBinding *src
){
	memcpy(dst, src, sizeof(*dst));
	dst->name = g_strdup(src->name);
	dst->location_name = g_strdup(src->location_name);
	dst->place_name = g_strdup(src->place_name);
	dst->region_name = g_strdup(src->region_name);
	dst->details = g_strdup(src->details);
	dst->faction_name = g_strdup(src->faction_name);
}

static LfQuestObjective *
objective_new(
	guint64               uid,
	const gchar          *quest,
	LfQuestObjectiveKind  kind
){
	LfQuestObjective *o;

	o = g_new0(LfQuestObjective, 1);
	o->uid = uid;
	o->quest = g_strdup(quest);
	o->kind = kind;
	lf_quest_binding_init(&o->site, NULL);
	o->count = -1;
	o->total = -1;
	return o;
}

LfQuestObjective *
lf_quest_objective_copy(const LfQuestObjective *objective)
{
	LfQuestObjective *copy;

	g_return_val_if_fail(objective != NULL, NULL);

	copy = g_new0(LfQuestObjective, 1);
	memcpy(copy, objective, sizeof(*copy));
	copy->quest = g_strdup(objective->quest);
	copy->task = g_strdup(objective->task);
	copy->resource = g_strdup(objective->resource);
	copy->item = g_strdup(objective->item);
	copy->target_name = g_strdup(objective->target_name);
	copy->text = g_strdup(objective->text);
	binding_copy_into(&copy->site, &objective->site);
	return copy;
}

void
lf_quest_objective_free(LfQuestObjective *objective)
{
	if (objective == NULL)
		return;
	g_free(objective->quest);
	g_free(objective->task);
	g_free(objective->resource);
	g_free(objective->item);
	g_free(objective->target_name);
	g_free(objective->text);
	lf_quest_binding_clear(&objective->site);
	g_free(objective);
}

G_DEFINE_BOXED_TYPE(LfQuestObjective, lf_quest_objective, lf_quest_objective_copy,
                    lf_quest_objective_free)

static LfQuestWaypoint *
waypoint_new(guint64 uid)
{
	LfQuestWaypoint *w;

	w = g_new0(LfQuestWaypoint, 1);
	w->uid = uid;
	w->step = LF_QUEST_WAYPOINT_STEP_NONE;
	w->distance = -1.0f;
	w->map_x = -1;
	w->map_y = -1;
	w->route_left = -1;
	return w;
}

LfQuestWaypoint *
lf_quest_waypoint_copy(const LfQuestWaypoint *waypoint)
{
	LfQuestWaypoint *copy;

	g_return_val_if_fail(waypoint != NULL, NULL);

	copy = g_new0(LfQuestWaypoint, 1);
	memcpy(copy, waypoint, sizeof(*copy));
	copy->label = g_strdup(waypoint->label);
	copy->objective = g_strdup(waypoint->objective);
	return copy;
}

void
lf_quest_waypoint_free(LfQuestWaypoint *waypoint)
{
	if (waypoint == NULL)
		return;
	g_free(waypoint->label);
	g_free(waypoint->objective);
	g_free(waypoint);
}

G_DEFINE_BOXED_TYPE(LfQuestWaypoint, lf_quest_waypoint, lf_quest_waypoint_copy,
                    lf_quest_waypoint_free)

LfQuestLogItem *
lf_quest_log_item_copy(const LfQuestLogItem *item)
{
	LfQuestLogItem *copy;
	guint i;

	g_return_val_if_fail(item != NULL, NULL);

	copy = g_new0(LfQuestLogItem, 1);
	memcpy(copy, item, sizeof(*copy));
	copy->quest = g_strdup(item->quest);
	copy->title = g_strdup(item->title);
	copy->zone = g_strdup(item->zone);
	copy->journal = g_strdup(item->journal);
	copy->objectives = g_ptr_array_new_with_free_func((GDestroyNotify)lf_quest_objective_free);
	for (i = 0; item->objectives != NULL && i < item->objectives->len; i++)
		g_ptr_array_add(copy->objectives,
		                lf_quest_objective_copy((const LfQuestObjective *)g_ptr_array_index(item->objectives, i)));
	return copy;
}

void
lf_quest_log_item_free(LfQuestLogItem *item)
{
	if (item == NULL)
		return;
	g_free(item->quest);
	g_free(item->title);
	g_free(item->zone);
	g_free(item->journal);
	if (item->objectives != NULL)
		g_ptr_array_unref(item->objectives);
	g_free(item);
}

G_DEFINE_BOXED_TYPE(LfQuestLogItem, lf_quest_log_item, lf_quest_log_item_copy,
                    lf_quest_log_item_free)

/* ------------------------------------------------------------------ */
/* objectives from the IR and the run's state                           */
/* ------------------------------------------------------------------ */

/* the resource index of an argument, -1 when it names none */
static gint
arg_resource(
	const LfQuestAction *action,
	guint                i
){
	if (i >= action->n_args)
		return -1;
	switch (action->args[i].kind) {
	case LF_QUEST_ARG_PLACE:
	case LF_QUEST_ARG_PERSON:
	case LF_QUEST_ARG_ITEM:
	case LF_QUEST_ARG_FOE:
	case LF_QUEST_ARG_CLOCK:
	case LF_QUEST_ARG_RESOURCE:
		return action->args[i].index;
	default:
		return -1;
	}
}

/* the task index of an argument, -1 when it names none */
static gint
arg_task(
	const LfQuestAction *action,
	guint                i
){
	if (i >= action->n_args || action->args[i].kind != LF_QUEST_ARG_TASK)
		return -1;
	return action->args[i].index;
}

/* a task whose setting changes nothing in the quest: no action names it
 * (a "when", a "clear", a "pc at"'s set) and its own actions, or its
 * conditions' messages, only speak or play a sound (O0A0AL00's "injured
 * foe": a line of the guard's, not a step of the initiation) */
static gboolean
task_inert(
	LfQuestRun *run,
	guint       task
){
	gboolean speaks;
	guint i;
	guint j;

	/* a task without actions of its own may be read by name (the main
	 * quest's "S.03"): only one that speaks and does nothing else is inert */
	speaks = FALSE;
	for (i = 0; i < lf_quest_get_action_count(run->quest); i++) {
		const LfQuestAction *other = lf_quest_get_action(run->quest, i);
		const LfQuestOpInfo *info = lf_quest_op_get_info(other->op);

		for (j = 0; j < other->n_args; j++)
			if (other->args[j].kind == LF_QUEST_ARG_TASK && other->args[j].index == (gint)task)
				return FALSE;
		if (other->task != task)
			continue;
		/* a condition's own message ("injured _foe_ saying 1025", S0000002's
		 * battlemage and knights, whose task does nothing more) speaks too */
		if (info->is_condition) {
			if (other->message != 0)
				speaks = TRUE;
			continue;
		}
		if (other->op != LF_QUEST_OP_SAY && other->op != LF_QUEST_OP_PLAY_SOUND &&
		    other->op != LF_QUEST_OP_PLAY_SOUND_ONCE)
			return FALSE;
		speaks = TRUE;
	}
	return speaks;
}

/* a resource of the run of @kind that is bound and neither hidden nor destroyed */
static gboolean
resource_usable(
	LfQuestRun          *run,
	gint                 resource,
	LfQuestResourceKind  kind
){
	const LfQuestResource *r;

	if (resource < 0 || (guint)resource >= lf_quest_get_resource_count(run->quest))
		return FALSE;
	r = lf_quest_get_resource(run->quest, (guint)resource);
	if (r->kind != kind)
		return FALSE;
	/* M24: a muted person ignores clicks (QuestResource.SetPlayerClicked),
	 * so nothing asked of them can be done: S0000002 mutes Helseth and
	 * King Eadwyre once the reply is delivered, and the brain went on
	 * taking the parchment to Eadwyre a hundred times */
	if (kind == LF_QUEST_RESOURCE_PERSON && (run->resources[resource].flags & LF_QUEST_RESOURCE_FLAG_MUTED) != 0)
		return FALSE;
	return (run->resources[resource].flags &
	        (LF_QUEST_RESOURCE_FLAG_HIDDEN | LF_QUEST_RESOURCE_FLAG_DESTROYED)) == 0;
}

/* the bound name of a resource, else its symbol */
static const gchar *
resource_name(
	LfQuestRun *run,
	gint        resource
){
	const LfQuestResourceState *state;

	if (resource < 0 || (guint)resource >= lf_quest_get_resource_count(run->quest))
		return "?";
	state = &run->resources[resource];
	if (state->bound && state->binding.name != NULL && state->binding.name[0] != '\0')
		return state->binding.name;
	return lf_quest_get_resource(run->quest, (guint)resource)->name;
}

/*
 * placed_site:
 * Where the run put a person, item or foe: the place of its last
 * completed "place npc / item / foe" action; for a person without one,
 * its own binding when that names a site (its home), once a "create
 * npc" of them has run (X0C00Y00's contact is created only when its foe
 * is dead: before that nobody stands there); for a foe without one that
 * a "create foe" spawns once a "pc at" sets its task, that place (the
 * foes come while the player is there: M0B1XY01's den).  FALSE when none.
 */
static gboolean
placed_site(
	LfQuestRun     *run,
	gint            resource,
	LfQuestBinding *out
){
	const LfQuestBinding *found;
	gboolean created;
	guint i;

	found = NULL;
	created = TRUE;
	for (i = 0; i < lf_quest_get_action_count(run->quest); i++) {
		const LfQuestAction *action;
		gint place;

		action = lf_quest_get_action(run->quest, i);
		if (action->op == LF_QUEST_OP_CREATE_NPC && arg_resource(action, 0) == resource &&
		    !run->actions[action->index].complete)
			created = FALSE;
		if (action->op != LF_QUEST_OP_PLACE_NPC && action->op != LF_QUEST_OP_PLACE_ITEM &&
		    action->op != LF_QUEST_OP_PLACE_FOE)
			continue;
		if (!run->actions[action->index].complete || arg_resource(action, 0) != resource)
			continue;
		place = arg_resource(action, 1);
		if (place >= 0 && (guint)place < lf_quest_get_resource_count(run->quest) &&
		    run->resources[place].bound &&
		    run->resources[place].binding.site_kind != LF_QUEST_SITE_NONE)
			found = &run->resources[place].binding;
	}
	/* a foe spawned around the player at a place: the place */
	for (i = 0; found == NULL && resource >= 0 && i < lf_quest_get_action_count(run->quest); i++) {
		const LfQuestAction *spawn = lf_quest_get_action(run->quest, i);
		guint j;

		if (spawn->op != LF_QUEST_OP_CREATE_FOE || arg_resource(spawn, 0) != resource)
			continue;
		for (j = 0; found == NULL && j < lf_quest_get_action_count(run->quest); j++) {
			const LfQuestAction *at = lf_quest_get_action(run->quest, j);
			gint place;

			if (at->op != LF_QUEST_OP_PC_AT || arg_task(at, 1) != (gint)spawn->task)
				continue;
			place = arg_resource(at, 0);
			if (place >= 0 && (guint)place < lf_quest_get_resource_count(run->quest) &&
			    run->resources[place].bound &&
			    run->resources[place].binding.site_kind != LF_QUEST_SITE_NONE)
				found = &run->resources[place].binding;
		}
	}
	if (found == NULL && created && resource >= 0 &&
	    lf_quest_get_resource(run->quest, (guint)resource)->kind == LF_QUEST_RESOURCE_PERSON &&
	    run->resources[resource].bound &&
	    run->resources[resource].binding.site_kind != LF_QUEST_SITE_NONE)
		found = &run->resources[resource].binding;
	/* M24: a story individual never placed holds court where the main
	 * quest's table says (S0000004's parchment back to Princess Morgiah:
	 * "has no site yet", and the brain waited for days) */
	if (found == NULL && created && resource >= 0 &&
	    lf_quest_get_resource(run->quest, (guint)resource)->kind == LF_QUEST_RESOURCE_PERSON) {
		gint faction = lf_quest_get_resource(run->quest, (guint)resource)->person_faction;
		gint map_x;
		gint map_y;

		if (faction > 0 && lf_main_quest_get_court(faction, &map_x, &map_y)) {
			lf_quest_binding_clear(out);
			out->site_kind = LF_QUEST_SITE_DUNGEON;
			out->map_x = map_x;
			out->map_y = map_y;
			out->faction_id = faction;
			return TRUE;
		}
	}
	if (found == NULL)
		return FALSE;
	lf_quest_binding_clear(out);
	binding_copy_into(out, found);
	return TRUE;
}

/* the foe a completed "give item ITEM to FOE" handed @item to, or -1
 * (S0000018: Gortwog gives the Lich dust to a mummy placed in a crypt) */
static gint
item_holder_foe(
	LfQuestRun *run,
	gint        item
){
	gint foe = -1;
	guint i;

	for (i = 0; i < lf_quest_get_action_count(run->quest); i++) {
		const LfQuestAction *action = lf_quest_get_action(run->quest, i);
		gint holder;

		if (action->op != LF_QUEST_OP_GIVE_ITEM || !run->actions[action->index].complete ||
		    arg_resource(action, 0) != item)
			continue;
		holder = arg_resource(action, 1);
		if (holder >= 0 && (guint)holder < lf_quest_get_resource_count(run->quest) &&
		    lf_quest_get_resource(run->quest, (guint)holder)->kind == LF_QUEST_RESOURCE_FOE)
			foe = holder;
	}
	return foe;
}

/* an item's site: the place of its last completed "place item" (not a
 * person's home: only an item the quest put somewhere) */
static gboolean
placed_item_site(
	LfQuestRun     *run,
	gint            item,
	LfQuestBinding *out
){
	const LfQuestBinding *found = NULL;
	guint i;

	for (i = 0; i < lf_quest_get_action_count(run->quest); i++) {
		const LfQuestAction *action = lf_quest_get_action(run->quest, i);
		gint place;

		if (action->op != LF_QUEST_OP_PLACE_ITEM || !run->actions[action->index].complete ||
		    arg_resource(action, 0) != item)
			continue;
		place = arg_resource(action, 1);
		if (place >= 0 && (guint)place < lf_quest_get_resource_count(run->quest) &&
		    run->resources[place].bound &&
		    run->resources[place].binding.site_kind != LF_QUEST_SITE_NONE)
			found = &run->resources[place].binding;
	}
	if (found == NULL)
		return FALSE;
	lf_quest_binding_clear(out);
	binding_copy_into(out, found);
	return TRUE;
}

/* a place's site, from its own binding */
static gboolean
place_site(
	LfQuestRun     *run,
	gint            place,
	LfQuestBinding *out
){
	if (place < 0 || !run->resources[place].bound ||
	    run->resources[place].binding.site_kind == LF_QUEST_SITE_NONE)
		return FALSE;
	lf_quest_binding_clear(out);
	binding_copy_into(out, &run->resources[place].binding);
	return TRUE;
}

/* "The Dirty Pit in Daggerfall", "Castle Llugwych", NULL without a site */
static gchar *
site_phrase(const LfQuestBinding *site)
{
	const gchar *name;
	const gchar *town;

	if (site->site_kind == LF_QUEST_SITE_NONE)
		return NULL;
	name = site->name != NULL && site->name[0] != '\0' ? site->name : NULL;
	town = site->location_name != NULL && site->location_name[0] != '\0' ? site->location_name : NULL;
	if (site->site_kind == LF_QUEST_SITE_BUILDING && name != NULL && town != NULL &&
	    g_strcmp0(name, town) != 0)
		return g_strdup_printf("%s in %s", name, town);
	if (site->site_kind == LF_QUEST_SITE_EXTERIOR && town != NULL)
		return g_strdup(town);
	return g_strdup(name != NULL ? name : town);
}

/* the objective's words */
static void
word_objective(LfQuestObjective *o)
{
	g_autofree gchar *where = NULL;
	const gchar *who;

	where = site_phrase(&o->site);
	who = o->target_name != NULL ? o->target_name : "?";
	switch (o->kind) {
	case LF_QUEST_OBJECTIVE_GO_TO:
		o->text = g_strdup_printf("Go to %s", where != NULL ? where : who);
		break;
	case LF_QUEST_OBJECTIVE_TALK_TO:
		o->text = where != NULL ? g_strdup_printf("Speak with %s at %s", who, where)
		                        : g_strdup_printf("Speak with %s", who);
		break;
	case LF_QUEST_OBJECTIVE_DELIVER:
		o->text = where != NULL
		          ? g_strdup_printf("Bring %s to %s at %s", o->item != NULL ? o->item : "it", who, where)
		          : g_strdup_printf("Bring %s to %s", o->item != NULL ? o->item : "it", who);
		break;
	case LF_QUEST_OBJECTIVE_FIND_ITEM:
		o->text = where != NULL ? g_strdup_printf("Find %s at %s", who, where)
		                        : g_strdup_printf("Find %s", who);
		break;
	case LF_QUEST_OBJECTIVE_GET_ITEM:
		o->text = g_strdup_printf("Obtain %s", who);
		break;
	case LF_QUEST_OBJECTIVE_DEFEAT:
		o->text = where != NULL ? g_strdup_printf("Defeat %s at %s", who, where)
		                        : g_strdup_printf("Defeat %s", who);
		break;
	case LF_QUEST_OBJECTIVE_WOUND:
		o->text = g_strdup_printf("Wound %s", who);
		break;
	case LF_QUEST_OBJECTIVE_FIND_FOE:
		o->text = g_strdup_printf("Find %s", who);
		break;
	case LF_QUEST_OBJECTIVE_LEAVE_ITEM:
		o->text = g_strdup_printf("Leave %s at %s", o->item != NULL ? o->item : "it",
		                          where != NULL ? where : who);
		break;
	case LF_QUEST_OBJECTIVE_CLEAR_LEVEL:
	default:
		/* "level N completed" is the player's level (DFU LevelCompleted) */
		o->text = o->total > 0 ? g_strdup_printf("Reach level %d", o->total) : g_strdup("Reach the next level");
		break;
	}
}

/* the list holds an objective of the kind and resources already.  A
 * delivery of two items of one name (S0000002: Helseth gives one of two
 * parchments, each with its own "toting ... and clicked") is carried
 * when either is: the one listed first is marked so */
static gboolean
objective_known(
	GPtrArray              *list,
	const LfQuestObjective *objective
){
	guint i;

	for (i = 0; i < list->len; i++) {
		LfQuestObjective *o;

		o = (LfQuestObjective *)g_ptr_array_index(list, i);
		/* court objectives (no resource) differ by their individual */
		if (o->kind == objective->kind && g_strcmp0(o->resource, objective->resource) == 0 &&
		    g_strcmp0(o->item, objective->item) == 0 &&
		    (o->resource != NULL || o->site.faction_id == objective->site.faction_id)) {
			if (objective->carried)
				o->carried = TRUE;
			return TRUE;
		}
	}
	return FALSE;
}

/*
 * objective_for:
 * The objective one action stands for, or NULL: a resource condition
 * of an unset task, or a "pc at" / "have" action waiting in a set task.
 */
static LfQuestObjective *
objective_for(
	LfQuestMachine      *machine,
	LfQuestRun          *run,
	guint                task,
	const LfQuestAction *action,
	GHashTable          *reached
){
	LfQuestObjective *o;
	const LfQuestTask *record;
	const LfQuestOpInfo *info;
	gboolean task_set;
	gint a;
	gint b;

	record = lf_quest_get_task(run->quest, task);
	info = lf_quest_op_get_info(action->op);
	task_set = lf_quest_machine_task_get(machine, run, task);
	if (run->tasks[task].dropped || record == NULL)
		return NULL;

	/* --- actions that wait inside a running task --- */
	if (!info->is_condition) {
		gint target;

		if (!task_set || run->actions[action->index].complete)
			return NULL;
		switch (action->op) {
		case LF_QUEST_OP_PC_AT:
			a = arg_resource(action, 0);
			target = arg_task(action, 1);
			if (!resource_usable(run, a, LF_QUEST_RESOURCE_PLACE) || target < 0 ||
			    lf_quest_machine_task_get(machine, run, (guint)target))
				return NULL;
			/* "pc at" keeps its task set only while the player is there
			 * (and quests clear it): once reached it is done */
			if (reached != NULL) {
				g_autofree gchar *key = NULL;

				key = g_strdup_printf("%" G_GUINT64_FORMAT ":%d", run->uid, target);
				if (g_hash_table_contains(reached, key))
					return NULL;
			}
			o = objective_new(run->uid, lf_quest_get_name(run->quest), LF_QUEST_OBJECTIVE_GO_TO);
			o->task = g_strdup(lf_quest_get_task(run->quest, (guint)target)->name);
			o->resource = g_strdup(lf_quest_get_resource(run->quest, (guint)a)->name);
			o->target_name = g_strdup(resource_name(run, a));
			place_site(run, a, &o->site);
			return o;
		case LF_QUEST_OP_HAVE_ITEM:
			a = arg_resource(action, 0);
			target = arg_task(action, 1);
			if (!resource_usable(run, a, LF_QUEST_RESOURCE_ITEM) || target < 0 ||
			    lf_quest_machine_task_get(machine, run, (guint)target) ||
			    lf_quest_world_player_has_item(machine->world, run->quest, run->uid, (guint)a))
				return NULL;
			o = objective_new(run->uid, lf_quest_get_name(run->quest), LF_QUEST_OBJECTIVE_GET_ITEM);
			o->task = g_strdup(lf_quest_get_task(run->quest, (guint)target)->name);
			o->resource = g_strdup(lf_quest_get_resource(run->quest, (guint)a)->name);
			o->target_name = g_strdup(resource_name(run, a));
			placed_site(run, a, &o->site);
			return o;
		default:
			return NULL;
		}
	}

	/* --- conditions of a task not set yet (and one that would change
	 * something in the quest) --- */
	if (task_set || task_inert(run, task))
		return NULL;
	o = NULL;
	switch (action->op) {
	case LF_QUEST_OP_CLICKED_NPC:
		a = arg_resource(action, 0);
		if (!resource_usable(run, a, LF_QUEST_RESOURCE_PERSON) ||
		    (run->resources[a].flags & LF_QUEST_RESOURCE_FLAG_MUTED) != 0)
			return NULL;
		o = objective_new(run->uid, lf_quest_get_name(run->quest), LF_QUEST_OBJECTIVE_TALK_TO);
		o->resource = g_strdup(lf_quest_get_resource(run->quest, (guint)a)->name);
		o->target_name = g_strdup(resource_name(run, a));
		placed_site(run, a, &o->site);
		break;
	case LF_QUEST_OP_TOTING_ITEM_AND_CLICKED_NPC:
		a = arg_resource(action, 0);
		b = arg_resource(action, 1);
		if (!resource_usable(run, a, LF_QUEST_RESOURCE_ITEM) ||
		    !resource_usable(run, b, LF_QUEST_RESOURCE_PERSON))
			return NULL;
		/* M24: the item not carried yet and placed somewhere by the quest
		 * (S0000017: Queen Akorithi's painting in Castle Wayrest): it is
		 * found there first; the delivery follows once it is carried */
		if (!lf_quest_world_player_has_item(machine->world, run->quest, run->uid, (guint)a)) {
			LfQuestBinding where;

			lf_quest_binding_init(&where, NULL);
			if (placed_item_site(run, a, &where)) {
				o = objective_new(run->uid, lf_quest_get_name(run->quest), LF_QUEST_OBJECTIVE_FIND_ITEM);
				o->resource = g_strdup(lf_quest_get_resource(run->quest, (guint)a)->name);
				o->target_name = g_strdup(resource_name(run, a));
				lf_quest_binding_clear(&o->site);
				binding_copy_into(&o->site, &where);
				lf_quest_binding_clear(&where);
				break;
			}
			lf_quest_binding_clear(&where);
			/* ... or given to a foe the quest placed: that foe first (the
			 * item is its loot; S0000018's Lich dust on a mummy in a crypt,
			 * where nothing else pointed and the chapter never moved) */
			{
				gint foe = item_holder_foe(run, a);

				/* (killed, the item lies in its body: found there, a body
				 * is looted as any pile; a run's "defeat" of a dead mummy
				 * ended at once, 23 times) */
				if (foe >= 0 && run->resources[foe].kills > 0) {
					o = objective_new(run->uid, lf_quest_get_name(run->quest), LF_QUEST_OBJECTIVE_FIND_ITEM);
					o->resource = g_strdup(lf_quest_get_resource(run->quest, (guint)a)->name);
					o->target_name = g_strdup(resource_name(run, a));
					placed_site(run, foe, &o->site);
					if (o->site.site_kind != LF_QUEST_SITE_NONE)
						break;
					lf_quest_objective_free(o);
					o = NULL;
				} else if (foe >= 0 && resource_usable(run, foe, LF_QUEST_RESOURCE_FOE)) {
					o = objective_new(run->uid, lf_quest_get_name(run->quest), LF_QUEST_OBJECTIVE_DEFEAT);
					o->resource = g_strdup(lf_quest_get_resource(run->quest, (guint)foe)->name);
					o->target_name = g_strdup(resource_name(run, foe));
					o->total = 1;
					o->count = MIN(run->resources[foe].kills, 1);
					placed_site(run, foe, &o->site);
					if (o->site.site_kind != LF_QUEST_SITE_NONE)
						break;
					lf_quest_objective_free(o);
					o = NULL;
				}
			}
		}
		o = objective_new(run->uid, lf_quest_get_name(run->quest), LF_QUEST_OBJECTIVE_DELIVER);
		o->resource = g_strdup(lf_quest_get_resource(run->quest, (guint)b)->name);
		o->target_name = g_strdup(resource_name(run, b));
		o->item = g_strdup(resource_name(run, a));
		o->carried = lf_quest_world_player_has_item(machine->world, run->quest, run->uid, (guint)a);
		placed_site(run, b, &o->site);
		break;
	case LF_QUEST_OP_CLICKED_ITEM:
		a = arg_resource(action, 0);
		if (!resource_usable(run, a, LF_QUEST_RESOURCE_ITEM) ||
		    lf_quest_world_player_has_item(machine->world, run->quest, run->uid, (guint)a))
			return NULL;
		o = objective_new(run->uid, lf_quest_get_name(run->quest), LF_QUEST_OBJECTIVE_FIND_ITEM);
		o->resource = g_strdup(lf_quest_get_resource(run->quest, (guint)a)->name);
		o->target_name = g_strdup(resource_name(run, a));
		placed_site(run, a, &o->site);
		break;
	case LF_QUEST_OP_KILLED_FOE:
		a = arg_resource(action, 0);
		if (!resource_usable(run, a, LF_QUEST_RESOURCE_FOE))
			return NULL;
		o = objective_new(run->uid, lf_quest_get_name(run->quest), LF_QUEST_OBJECTIVE_DEFEAT);
		o->resource = g_strdup(lf_quest_get_resource(run->quest, (guint)a)->name);
		o->target_name = g_strdup(resource_name(run, a));
		o->total = action->n_args > 1 && action->args[1].kind == LF_QUEST_ARG_INT
		           ? (gint)MAX(action->args[1].value, 1) : 1;
		o->count = MIN(run->resources[a].kills, o->total);
		placed_site(run, a, &o->site);
		break;
	case LF_QUEST_OP_INJURED_FOE:
	case LF_QUEST_OP_CLICKED_FOE:
		a = arg_resource(action, 0);
		if (!resource_usable(run, a, LF_QUEST_RESOURCE_FOE))
			return NULL;
		o = objective_new(run->uid, lf_quest_get_name(run->quest),
		                  action->op == LF_QUEST_OP_INJURED_FOE ? LF_QUEST_OBJECTIVE_WOUND
		                                                        : LF_QUEST_OBJECTIVE_FIND_FOE);
		o->resource = g_strdup(lf_quest_get_resource(run->quest, (guint)a)->name);
		o->target_name = g_strdup(resource_name(run, a));
		placed_site(run, a, &o->site);
		break;
	case LF_QUEST_OP_DROPPED_ITEM_AT_PLACE:
		a = arg_resource(action, 0);
		b = arg_resource(action, 1);
		if (!resource_usable(run, a, LF_QUEST_RESOURCE_ITEM) ||
		    !resource_usable(run, b, LF_QUEST_RESOURCE_PLACE))
			return NULL;
		o = objective_new(run->uid, lf_quest_get_name(run->quest), LF_QUEST_OBJECTIVE_LEAVE_ITEM);
		o->resource = g_strdup(lf_quest_get_resource(run->quest, (guint)b)->name);
		o->target_name = g_strdup(resource_name(run, b));
		o->item = g_strdup(resource_name(run, a));
		o->carried = lf_quest_world_player_has_item(machine->world, run->quest, run->uid, (guint)a);
		place_site(run, b, &o->site);
		break;
	case LF_QUEST_OP_LEVEL_COMPLETED:
		o = objective_new(run->uid, lf_quest_get_name(run->quest), LF_QUEST_OBJECTIVE_CLEAR_LEVEL);
		if (action->n_args > 0 && action->args[0].kind == LF_QUEST_ARG_INT) {
			o->total = (gint)action->args[0].value;
			o->count = MIN(lf_quest_world_get_player_level(machine->world), o->total);
		}
		break;
	case LF_QUEST_OP_WHEN_NPC_IS_AVAILABLE: {
		gint map_x;
		gint map_y;

		/* a story individual clicked at court (S0000999's royals): where
		 * they hold court is in the main quest's table; the names come
		 * from the session (lf_quest_guidance_get_objectives()) */
		if (action->n_args < 1 || action->args[0].kind != LF_QUEST_ARG_INT ||
		    !lf_main_quest_get_court((gint)action->args[0].value, &map_x, &map_y))
			return NULL;
		/* G7: the courts are an objective once the story has sent the player there: a new
		 * game starts S0000999 with _BRISIEN, and until Lady Brisienna has handed
		 * the letter over (her task S.03, or the run ended) the royals are not the
		 * next thing to do */
		{
			guint64 opening;
			LfQuestRun *letter;

			opening = lf_quest_machine_find_quest(machine, "_BRISIEN");
			letter = opening != 0 ? lf_quest_machine_find_run(machine, opening) : NULL;
			if (letter != NULL && !letter->complete &&
			    !lf_quest_machine_is_task_set(machine, opening, "S.03"))
				return NULL;
		}
		o = objective_new(run->uid, lf_quest_get_name(run->quest), LF_QUEST_OBJECTIVE_TALK_TO);
		o->site.site_kind = LF_QUEST_SITE_DUNGEON;
		o->site.map_x = map_x;
		o->site.map_y = map_y;
		o->site.faction_id = (gint)action->args[0].value;
		o->target_name = g_strdup_printf("faction %d", o->site.faction_id);
		break;
	}
	default:
		return NULL;
	}
	o->task = g_strdup(record->name);
	return o;
}

/*
 * global_place_objective:
 * M24: a run waiting on a global variable (a GLOBAL_VAR task not set)
 * with a dungeon or a location's exterior among its usable places: a
 * GO_TO the first such place's dungeon (the global's setter is an RDB
 * action object), the task the global's.  NULL otherwise.
 */
static LfQuestObjective *
global_place_objective(
	LfQuestMachine *machine,
	LfQuestRun     *run
){
	LfQuestObjective *o;
	const LfQuestTask *waits = NULL;
	guint task;
	guint r;

	for (task = 0; task < lf_quest_get_task_count(run->quest) && waits == NULL; task++) {
		const LfQuestTask *record = lf_quest_get_task(run->quest, task);

		if (record != NULL && record->kind == LF_QUEST_TASK_GLOBAL_VAR && record->global_var >= 0 &&
		    !run->tasks[task].dropped && !lf_quest_machine_task_get(machine, run, task))
			waits = record;
	}
	if (waits == NULL)
		return NULL;
	for (r = 0; r < lf_quest_get_resource_count(run->quest); r++) {
		if (!resource_usable(run, (gint)r, LF_QUEST_RESOURCE_PLACE) || !run->resources[r].bound ||
		    (run->resources[r].binding.site_kind != LF_QUEST_SITE_DUNGEON &&
		     run->resources[r].binding.site_kind != LF_QUEST_SITE_EXTERIOR))
			continue;
		o = objective_new(run->uid, lf_quest_get_name(run->quest), LF_QUEST_OBJECTIVE_GO_TO);
		o->task = g_strdup(waits->name);
		o->resource = g_strdup(lf_quest_get_resource(run->quest, r)->name);
		o->target_name = g_strdup(resource_name(run, (gint)r));
		place_site(run, (gint)r, &o->site);
		/* a location's exterior (L.00 of S0000022 binds the tomb's): its
		 * dungeon, where every RDB action object, the global's setter
		 * among them, stands */
		o->site.site_kind = LF_QUEST_SITE_DUNGEON;
		return o;
	}
	return NULL;
}

/*
 * collect:
 * lf_quest_objectives_collect() with the tasks the guidance saw set
 * ("uid:task index" keys, nullable): a "pc at" whose task was ever set
 * is done.
 */
static GPtrArray *
collect(
	LfQuestMachine *machine,
	guint64         uid,
	GHashTable     *reached
){
	GPtrArray *out;
	LfQuestRun *run;
	guint task;

	out = g_ptr_array_new_with_free_func((GDestroyNotify)lf_quest_objective_free);
	run = lf_quest_machine_find_run(machine, uid);
	if (run == NULL || !run->started || run->complete || run->held)
		return out;
	for (task = 0; task < lf_quest_get_task_count(run->quest); task++) {
		guint n;
		guint i;

		n = lf_quest_get_task_action_count(run->quest, task);
		for (i = 0; i < n; i++) {
			LfQuestObjective *o;

			o = objective_for(machine, run, task, lf_quest_get_task_action(run->quest, task, i),
			                  reached);
			if (o == NULL)
				continue;
			if (objective_known(out, o)) {
				lf_quest_objective_free(o);
				continue;
			}
			word_objective(o);
			g_ptr_array_add(out, o);
		}
	}
	/* M24: nothing else asked, and the quest waits on a global variable
	 * a dungeon of its own sets (S0000022 after Medora's powder: "find
	 * his tomb and use it"; global 43, set by the coffin's action in
	 * Lysandus' Tomb, place L.00): a GO_TO there, where the player finds
	 * what sets it */
	if (out->len == 0) {
		LfQuestObjective *o = global_place_objective(machine, run);

		if (o != NULL) {
			word_objective(o);
			g_ptr_array_add(out, o);
		}
	}
	return out;
}

GPtrArray *
lf_quest_objectives_collect(
	LfQuestMachine *machine,
	guint64         uid
){
	g_return_val_if_fail(LF_IS_QUEST_MACHINE(machine), NULL);

	return collect(machine, uid, NULL);
}

/* ------------------------------------------------------------------ */
/* the guidance                                                        */
/* ------------------------------------------------------------------ */

/* a (run, resource) pair: places asked about, clocks announced */
typedef struct {
	guint64 uid;
	guint   resource;
} Pair;

/* a quest question's words, kept so a save and a load can ask it again */
typedef struct {
	guint64  uid;
	guint    message;
	gchar   *text;     /* the lines joined with newlines */
} PromptText;

static void
prompt_text_free(gpointer data)
{
	PromptText *p;

	p = (PromptText *)data;
	g_free(p->text);
	g_free(p);
}

/* the walk grid path last asked for */
typedef struct {
	gboolean  valid;
	gchar    *space;     /* the space key it belongs to */
	gfloat    start[3];
	gfloat    goal[3];
	gfloat   *points;    /* corners, three floats each */
	guint     n_floats;
	gint64    stamp;     /* monotonic time it was planned (exteriors) */
	guint     reached;   /* first float index not passed yet (exteriors): only grows */
} PathCache;

struct _LfQuestGuidance {
	GObject           parent_instance;

	LfQuestMachine   *machine;      /* weak */
	LfConfig         *config;       /* owned, nullable */
	LfSession        *session;      /* weak, NULL headless */
	LfHookBus        *hooks;        /* owned, nullable */
	GArray           *hook_ids;     /* guint */
	gulong            machine_ids[4];
	gulong            config_id;

	LrgQuestTracker  *tracker;
	GArray           *abandoned;    /* guint64 */
	GArray           *asked;        /* Pair: (uid, place or person) */
	GArray           *heralded;     /* Pair: (uid, clock) whose last day was called */
	GHashTable       *reached;      /* "uid:task" of tasks seen set (a "pc at" done) */
	GHashTable       *in_log;       /* uid (gint64 *) of runs announced in the log ->
	                                 * GINT_TO_POINTER(journal steps seen + 1) */
	gint              tier;         /* the character's, -1 none */
	PathCache         path;
	LfRoadRoute      *route;        /* the roads' route of the travel step, owned */
	gint              route_to[2];  /* its destination pixel */
	gint              no_route[4];  /* from x, y to x, y the roads have no route for (-1: none) */
	gboolean          roads_tried;  /* lf_journey_ensure_roads() was asked for */
	GHashTable       *prompts;      /* prompt id (guint) -> PromptText: the open questions' words */
	gboolean          replay;       /* restored prompts are shown again on the next tick */
	GPtrArray        *sources;      /* LfQuestObjectiveSource (owned refs) */
	GArray           *source_ids;   /* gulong "changed" handlers, by index */
	GHashTable       *chosen;       /* M24: uid (gint64 *) -> the objective's text the
	                                 * waypoint leads to first (lf_quest_guidance_set_objective()) */
};

G_DEFINE_TYPE(LfQuestGuidance, lf_quest_guidance, G_TYPE_OBJECT)

enum {
	SIGNAL_HERALD,
	SIGNAL_CHANGED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

static void
path_clear(PathCache *path)
{
	g_clear_pointer(&path->space, g_free);
	g_clear_pointer(&path->points, g_free);
	path->n_floats = 0;
	path->reached = 0;
	path->valid = FALSE;
}

static void
disconnect_all(LfQuestGuidance *self)
{
	guint i;

	if (self->hooks != NULL) {
		for (i = 0; i < self->hook_ids->len; i++)
			lf_hook_bus_disconnect(self->hooks, g_array_index(self->hook_ids, guint, i));
	}
	g_array_set_size(self->hook_ids, 0);
	if (self->machine != NULL) {
		for (i = 0; i < G_N_ELEMENTS(self->machine_ids); i++) {
			if (self->machine_ids[i] != 0)
				g_signal_handler_disconnect(self->machine, self->machine_ids[i]);
			self->machine_ids[i] = 0;
		}
		g_object_remove_weak_pointer(G_OBJECT(self->machine), (gpointer *)&self->machine);
		self->machine = NULL;
	}
	if (self->config != NULL && self->config_id != 0) {
		g_signal_handler_disconnect(self->config, self->config_id);
		self->config_id = 0;
	}
	if (self->session != NULL) {
		g_object_remove_weak_pointer(G_OBJECT(self->session), (gpointer *)&self->session);
		self->session = NULL;
	}
	/* the objective sources: their "changed" handlers, then the refs */
	for (i = 0; i < self->sources->len; i++)
		g_signal_handler_disconnect(g_ptr_array_index(self->sources, i),
		                            g_array_index(self->source_ids, gulong, i));
	g_array_set_size(self->source_ids, 0);
	g_ptr_array_set_size(self->sources, 0);
}

static void
lf_quest_guidance_dispose(GObject *object)
{
	LfQuestGuidance *self;

	self = LF_QUEST_GUIDANCE(object);
	disconnect_all(self);
	g_clear_object(&self->hooks);
	g_clear_object(&self->config);
	G_OBJECT_CLASS(lf_quest_guidance_parent_class)->dispose(object);
}

static void
lf_quest_guidance_finalize(GObject *object)
{
	LfQuestGuidance *self;

	self = LF_QUEST_GUIDANCE(object);
	g_clear_object(&self->tracker);
	g_array_unref(self->hook_ids);
	g_array_unref(self->abandoned);
	g_array_unref(self->asked);
	g_hash_table_unref(self->prompts);
	g_array_unref(self->heralded);
	g_hash_table_unref(self->reached);
	g_hash_table_unref(self->in_log);
	g_hash_table_unref(self->chosen);
	g_ptr_array_unref(self->sources);
	g_array_unref(self->source_ids);
	path_clear(&self->path);
	g_clear_pointer(&self->route, lf_road_route_unref);
	G_OBJECT_CLASS(lf_quest_guidance_parent_class)->finalize(object);
}

static void
lf_quest_guidance_class_init(LfQuestGuidanceClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_quest_guidance_dispose;
	object_class->finalize = lf_quest_guidance_finalize;

	signals[SIGNAL_HERALD] = g_signal_new("herald", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0,
	                                      NULL, NULL, NULL, G_TYPE_NONE, 3, G_TYPE_UINT64,
	                                      LF_TYPE_QUEST_HERALD_KIND, G_TYPE_STRING);
	signals[SIGNAL_CHANGED] = g_signal_new("changed", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0,
	                                       NULL, NULL, NULL, G_TYPE_NONE, 0);
}

static void
lf_quest_guidance_init(LfQuestGuidance *self)
{
	self->hook_ids = g_array_new(FALSE, FALSE, sizeof(guint));
	self->tracker = lrg_quest_tracker_new(5);
	self->abandoned = g_array_new(FALSE, FALSE, sizeof(guint64));
	self->asked = g_array_new(FALSE, FALSE, sizeof(Pair));
	self->prompts = g_hash_table_new_full(g_direct_hash, g_direct_equal, NULL, prompt_text_free);
	self->heralded = g_array_new(FALSE, FALSE, sizeof(Pair));
	self->reached = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	self->in_log = g_hash_table_new_full(g_int64_hash, g_int64_equal, g_free, NULL);
	self->chosen = g_hash_table_new_full(g_int64_hash, g_int64_equal, g_free, g_free);
	self->tier = -1;
	self->no_route[0] = self->no_route[1] = self->no_route[2] = self->no_route[3] = -1;
	self->sources = g_ptr_array_new_with_free_func(g_object_unref);
	self->source_ids = g_array_new(FALSE, FALSE, sizeof(gulong));
}

/* the objective source that owns @uid (a run still going), or NULL */
static LfQuestObjectiveSource *
source_for(
	LfQuestGuidance *self,
	guint64          uid
){
	guint i;

	if (uid < LF_QUEST_OBJECTIVE_SOURCE_UID_BASE)
		return NULL;
	for (i = 0; i < self->sources->len; i++) {
		LfQuestObjectiveSource *source;

		source = (LfQuestObjectiveSource *)g_ptr_array_index(self->sources, i);
		if (lf_quest_objective_source_owns(source, uid))
			return source;
	}
	return NULL;
}

/* a uid in the sources' range (owned or gone): never a machine run */
static gboolean
source_range(guint64 uid)
{
	return uid >= LF_QUEST_OBJECTIVE_SOURCE_UID_BASE;
}

/* --- small helpers --- */

static gboolean
config_bool(
	LfQuestGuidance *self,
	const gchar     *key,
	gboolean         fallback
){
	gboolean value;

	if (self->config == NULL)
		return fallback;
	value = fallback;
	g_object_get(self->config, key, &value, NULL);
	return value;
}

static gchar *
uid_id(guint64 uid)
{
	return g_strdup_printf("%" G_GUINT64_FORMAT, uid);
}

static gboolean
pair_index(
	GArray  *pairs,
	guint64  uid,
	guint    resource,
	guint   *out
){
	guint i;

	for (i = 0; i < pairs->len; i++) {
		const Pair *p;

		p = &g_array_index(pairs, Pair, i);
		if (p->uid == uid && p->resource == resource) {
			if (out != NULL)
				*out = i;
			return TRUE;
		}
	}
	return FALSE;
}

static gint
abandoned_index(
	LfQuestGuidance *self,
	guint64          uid
){
	guint i;

	for (i = 0; i < self->abandoned->len; i++) {
		if (g_array_index(self->abandoned, guint64, i) == uid)
			return (gint)i;
	}
	return -1;
}

/* forgets a run everywhere (it ended or vanished) */
static void
forget_run(
	LfQuestGuidance *self,
	guint64          uid
){
	g_autofree gchar *id = NULL;
	gint64 key;
	gint index;
	guint i;

	id = uid_id(uid);
	lrg_quest_tracker_untrack(self->tracker, id);
	index = abandoned_index(self, uid);
	if (index >= 0)
		g_array_remove_index(self->abandoned, (guint)index);
	for (i = self->asked->len; i > 0; i--) {
		if (g_array_index(self->asked, Pair, i - 1).uid == uid)
			g_array_remove_index(self->asked, i - 1);
	}
	for (i = self->heralded->len; i > 0; i--) {
		if (g_array_index(self->heralded, Pair, i - 1).uid == uid)
			g_array_remove_index(self->heralded, i - 1);
	}
	key = (gint64)uid;
	g_hash_table_remove(self->in_log, &key);
	{
		g_autofree gchar *prefix = g_strdup_printf("%" G_GUINT64_FORMAT ":", uid);
		GHashTableIter iter;
		gpointer item;

		g_hash_table_iter_init(&iter, self->reached);
		while (g_hash_table_iter_next(&iter, &item, NULL)) {
			if (g_str_has_prefix((const gchar *)item, prefix))
				g_hash_table_iter_remove(&iter);
		}
	}
}

/* the run is active (started, not finished, not a held offer) */
static gboolean
run_active(
	LfQuestGuidance *self,
	guint64          uid
){
	if (source_range(uid))
		return source_for(self, uid) != NULL;
	return self->machine != NULL &&
	       lf_quest_machine_get_status(self->machine, uid) == LF_QUEST_STATUS_ACTIVE &&
	       !lf_quest_machine_is_held(self->machine, uid);
}

const gchar *
lf_quest_journal_without_date(const gchar *journal)
{
	const gchar *colon;
	const gchar *start;

	g_return_val_if_fail(journal != NULL, NULL);

	/* journal steps open with the date ("%qdt:"): skip to its colon */
	start = journal;
	colon = strchr(journal, ':');
	if (colon != NULL && colon - journal < 32 && colon[1] != '\0')
		start = colon + 1;
	while (*start == ' ')
		start++;
	return start;
}

/* the latest journal step of a run, its lines joined, "<ce>" stripped */
static gchar *
latest_journal(
	LfQuestGuidance *self,
	guint64          uid
){
	g_autoptr(GPtrArray) log = NULL;
	const LfQuestLogEntry *entry;
	GString *text;
	guint l;

	log = lf_quest_machine_get_log(self->machine, uid);
	if (log == NULL || log->len == 0)
		return NULL;
	entry = (const LfQuestLogEntry *)g_ptr_array_index(log, log->len - 1);
	text = g_string_new(NULL);
	for (l = 0; entry->lines != NULL && entry->lines[l] != NULL; l++) {
		const gchar *line;

		line = entry->lines[l];
		if (g_str_has_prefix(line, "<ce>"))
			line += 4;
		if (text->len > 0 && line[0] != '\0')
			g_string_append_c(text, ' ');
		g_string_append(text, line);
	}
	return g_string_free(text, FALSE);
}

/* the number of journal steps of a run */
static gint
log_steps(
	LfQuestGuidance *self,
	guint64          uid
){
	g_autoptr(GPtrArray) log = NULL;

	log = lf_quest_machine_get_log(self->machine, uid);
	return log != NULL ? (gint)log->len : 0;
}

/* remembers a run as in the log with its journal steps */
static void
remember_in_log(
	LfQuestGuidance *self,
	guint64          uid
){
	gint64 *key;

	key = g_new(gint64, 1);
	*key = (gint64)uid;
	g_hash_table_insert(self->in_log, key, GINT_TO_POINTER(log_steps(self, uid) + 1));
}

/*
 * the title: the display name, else the start of the journal (whole
 * words, at most TITLE_MAX_CHARS, an ellipsis when cut), else the name
 */
static gchar *
quest_title(
	LfQuestGuidance *self,
	guint64          uid,
	const gchar     *journal
){
	LfQuest *quest;
	const gchar *display;

	quest = lf_quest_machine_get_quest(self->machine, uid);
	display = quest != NULL ? lf_quest_get_display_name(quest) : NULL;
	if (display != NULL && display[0] != '\0')
		return g_strdup(display);
	if (journal != NULL && journal[0] != '\0') {
		const gchar *start;
		g_autofree gchar *words = NULL;
		glong length;

		start = lf_quest_journal_without_date(journal);
		length = g_utf8_strlen(start, -1);
		if (length <= TITLE_MAX_CHARS)
			return g_strdup(start);
		words = g_utf8_substring(start, 0, TITLE_MAX_CHARS);
		if (strrchr(words, ' ') != NULL && strrchr(words, ' ') > words + 8)
			*strrchr(words, ' ') = '\0';
		return g_strdup_printf("%s...", words);
	}
	/* no journal: what the quest asks first ("Speak with Lady Brisienna") */
	{
		g_autoptr(GPtrArray) objectives = NULL;
		const LfQuestObjective *o;

		/* named as the session knows them (a court's individual) */
		objectives = lf_quest_guidance_get_objectives(self, uid);
		o = objectives->len > 0 ? (const LfQuestObjective *)g_ptr_array_index(objectives, 0) : NULL;
		if (o != NULL && o->target_name != NULL && o->kind != LF_QUEST_OBJECTIVE_GO_TO &&
		    o->kind != LF_QUEST_OBJECTIVE_CLEAR_LEVEL) {
			switch (o->kind) {
			case LF_QUEST_OBJECTIVE_TALK_TO:
			case LF_QUEST_OBJECTIVE_DELIVER:
				return g_strdup_printf("%s awaits", o->target_name);
			default:
				return g_strdup(o->target_name);
			}
		}
	}
	return g_strdup(quest != NULL ? lf_quest_get_name(quest) : "?");
}

/*
 * in_log:
 * The run appears in the log: it has a journal step, or an objective
 * that is more than being somewhere (a person, an item, a foe).  The
 * story's background watchers (S0000977 waits for the player in
 * Daggerfall by night) have neither and stay out.
 */
static gboolean
in_log(
	LfQuestGuidance *self,
	guint64          uid
){
	g_autoptr(GPtrArray) log = NULL;
	g_autoptr(GPtrArray) objectives = NULL;
	guint i;

	if (!run_active(self, uid))
		return FALSE;
	if (source_range(uid))
		return TRUE;
	log = lf_quest_machine_get_log(self->machine, uid);
	if (log != NULL && log->len > 0)
		return TRUE;
	objectives = collect(self->machine, uid, self->reached);
	for (i = 0; i < objectives->len; i++) {
		const LfQuestObjective *o;

		o = (const LfQuestObjective *)g_ptr_array_index(objectives, i);
		/* a court objective (no resource) is a watcher's condition too */
		if (o->kind != LF_QUEST_OBJECTIVE_GO_TO && o->kind != LF_QUEST_OBJECTIVE_CLEAR_LEVEL &&
		    o->resource != NULL)
			return TRUE;
	}
	return FALSE;
}

/* the earliest running clock's seconds left, -1 without */
static gint
run_deadline(
	LfQuestGuidance *self,
	guint64          uid,
	gint            *out_clock
){
	LfQuest *quest;
	gint best;
	guint i;

	quest = lf_quest_machine_get_quest(self->machine, uid);
	best = -1;
	if (out_clock != NULL)
		*out_clock = -1;
	for (i = 0; quest != NULL && i < lf_quest_get_resource_count(quest); i++) {
		const LfQuestResource *r;
		gboolean running;
		gint remaining;

		r = lf_quest_get_resource(quest, i);
		if (r->kind != LF_QUEST_RESOURCE_CLOCK ||
		    !lf_quest_machine_get_clock(self->machine, uid, r->name, &running, &remaining) ||
		    !running)
			continue;
		remaining = MAX(remaining, 0);
		if (best < 0 || remaining < best) {
			best = remaining;
			if (out_clock != NULL)
				*out_clock = (gint)i;
		}
	}
	return best;
}

/* --- the herald and the hooks --- */

static void
emit_changed(LfQuestGuidance *self)
{
	path_clear(&self->path);
	g_signal_emit(self, signals[SIGNAL_CHANGED], 0);
}

static void
herald(
	LfQuestGuidance   *self,
	guint64            uid,
	LfQuestHeraldKind  kind,
	const gchar       *title
){
	g_autofree gchar *text = NULL;
	const gchar *name;

	name = title != NULL ? title : "?";
	switch (kind) {
	case LF_QUEST_HERALD_STARTED:         text = g_strdup_printf("New quest: %s", name); break;
	case LF_QUEST_HERALD_JOURNAL_UPDATED: text = g_strdup_printf("Journal updated: %s", name); break;
	case LF_QUEST_HERALD_DONE:            text = g_strdup_printf("Quest complete: %s", name); break;
	case LF_QUEST_HERALD_FAILED:          text = g_strdup_printf("Quest failed: %s", name); break;
	case LF_QUEST_HERALD_LAST_DAY:
	default:                              text = g_strdup_printf("Last day: %s", name); break;
	}
	if (self->hooks != NULL) {
		g_autoptr(LfHookEvent) event = NULL;
		LfQuest *quest;

		quest = self->machine != NULL ? lf_quest_machine_get_quest(self->machine, uid) : NULL;
		event = lf_hook_event_new(LF_HOOK_QUEST_HERALD);
		lf_hook_event_set_int(event, "uid", (gint64)uid);
		lf_hook_event_set_string(event, "quest", quest != NULL ? lf_quest_get_name(quest) : "");
		lf_hook_event_set_string(event, "kind", lf_enum_to_nick(LF_TYPE_QUEST_HERALD_KIND, (gint)kind));
		lf_hook_event_set_string(event, "title", title != NULL ? title : "");
		lf_hook_event_set_string(event, "text", text);
		/* a consuming handler announces it its own way */
		if (lf_hook_bus_emit(self->hooks, event))
			return;
	}
	g_signal_emit(self, signals[SIGNAL_HERALD], 0, uid, kind, text);
}

static void
emit_tracked(
	LfQuestGuidance *self,
	guint64          uid,
	gboolean         tracked
){
	g_autoptr(LfHookEvent) event = NULL;
	LfQuest *quest;

	if (self->hooks == NULL)
		return;
	quest = self->machine != NULL ? lf_quest_machine_get_quest(self->machine, uid) : NULL;
	event = lf_hook_event_new(LF_HOOK_QUEST_TRACKED);
	lf_hook_event_set_int(event, "uid", (gint64)uid);
	lf_hook_event_set_string(event, "quest", quest != NULL ? lf_quest_get_name(quest) : "");
	lf_hook_event_set_boolean(event, "tracked", tracked);
	lf_hook_bus_emit(self->hooks, event);
}

/* FALSE when a handler of quest-abandoned denied */
static gboolean
abandon_allowed(
	LfQuestGuidance *self,
	guint64          uid,
	gboolean         abandon
){
	g_autoptr(LfHookEvent) event = NULL;
	LfQuest *quest;

	if (self->hooks == NULL)
		return TRUE;
	quest = self->machine != NULL ? lf_quest_machine_get_quest(self->machine, uid) : NULL;
	event = lf_hook_event_new(LF_HOOK_QUEST_ABANDONED);
	lf_hook_event_set_int(event, "uid", (gint64)uid);
	lf_hook_event_set_string(event, "quest", quest != NULL ? lf_quest_get_name(quest) : "");
	lf_hook_event_set_boolean(event, "abandon", abandon);
	return lf_hook_bus_emit(self->hooks, event);
}

/*
 * note_in_log:
 * A run that reached the log for the first time: announced, and
 * tracked with quests.auto-track.  FALSE when it is not in the log.
 */
static gboolean
note_in_log(
	LfQuestGuidance *self,
	guint64          uid,
	gboolean         announce
){
	g_autofree gchar *journal = NULL;
	g_autofree gchar *title = NULL;
	gint64 lookup;

	lookup = (gint64)uid;
	if (g_hash_table_contains(self->in_log, &lookup))
		return TRUE;
	if (abandoned_index(self, uid) >= 0 || !in_log(self, uid))
		return FALSE;
	remember_in_log(self, uid);
	if (config_bool(self, "quests-auto-track", TRUE))
		lf_quest_guidance_set_tracked(self, uid, TRUE);
	if (announce) {
		journal = latest_journal(self, uid);
		title = quest_title(self, uid, journal);
		herald(self, uid, LF_QUEST_HERALD_STARTED, title);
	}
	return TRUE;
}

static void
on_quest_started(
	LfQuestMachine *machine,
	guint64         uid,
	const gchar    *name,
	gpointer        user_data
){
	LfQuestGuidance *self;

	(void)machine;
	(void)name;
	self = LF_QUEST_GUIDANCE(user_data);
	if (note_in_log(self, uid, TRUE))
		emit_changed(self);
}

static void
on_quest_ended(
	LfQuestMachine *machine,
	guint64         uid,
	const gchar    *name,
	gboolean        success,
	gpointer        user_data
){
	LfQuestGuidance *self;
	g_autofree gchar *journal = NULL;
	g_autofree gchar *title = NULL;
	gint64 key;
	gboolean listed;

	(void)name;
	self = LF_QUEST_GUIDANCE(user_data);
	key = (gint64)uid;
	listed = g_hash_table_contains(self->in_log, &key);
	if (listed && lf_quest_machine_get_quest(machine, uid) != NULL) {
		journal = latest_journal(self, uid);
		title = quest_title(self, uid, journal);
	}
	forget_run(self, uid);
	if (listed)
		herald(self, uid, success ? LF_QUEST_HERALD_DONE : LF_QUEST_HERALD_FAILED, title);
	emit_changed(self);
}

static void
on_journal_changed(
	LfQuestMachine *machine,
	guint64         uid,
	gpointer        user_data
){
	LfQuestGuidance *self;
	g_autofree gchar *journal = NULL;
	g_autofree gchar *title = NULL;
	gint64 key;
	gboolean known;
	gint seen;
	gint steps;

	(void)machine;
	self = LF_QUEST_GUIDANCE(user_data);
	key = (gint64)uid;
	seen = GPOINTER_TO_INT(g_hash_table_lookup(self->in_log, &key)) - 1;
	known = seen >= 0;
	/* a quest without a journal so far enters the log with its first step */
	if (!note_in_log(self, uid, TRUE))
		return;
	steps = log_steps(self, uid);
	/* a new step after the first one (the first comes with "New quest") */
	if (known && seen > 0 && steps > seen && abandoned_index(self, uid) < 0) {
		journal = latest_journal(self, uid);
		if (journal != NULL) {
			title = quest_title(self, uid, journal);
			herald(self, uid, LF_QUEST_HERALD_JOURNAL_UPDATED, title);
		}
	}
	remember_in_log(self, uid);
	emit_changed(self);
}

/* a task set: a "pc at" waiting for it is done for good */
static void
on_task_changed(
	LfQuestMachine *machine,
	guint64         uid,
	const gchar    *task,
	gboolean        set,
	gpointer        user_data
){
	LfQuestGuidance *self;
	LfQuest *quest;
	gint index;

	self = LF_QUEST_GUIDANCE(user_data);
	quest = lf_quest_machine_get_quest(machine, uid);
	if (!set || quest == NULL || task == NULL)
		return;
	index = lf_quest_find_task(quest, task);
	if (index >= 0)
		g_hash_table_add(self->reached, g_strdup_printf("%" G_GUINT64_FORMAT ":%d", uid, index));
}

static void
on_max_tracked(
	GObject    *object,
	GParamSpec *pspec,
	gpointer    user_data
){
	LfQuestGuidance *self;
	gint max_tracked;

	(void)pspec;
	self = LF_QUEST_GUIDANCE(user_data);
	max_tracked = 5;
	g_object_get(object, "quests-max-tracked", &max_tracked, NULL);
	lrg_quest_tracker_set_max_tracked(self->tracker, (guint)MAX(max_tracked, 1));
}

static void
set_machine(
	LfQuestGuidance *self,
	LfQuestMachine  *machine
){
	self->machine = machine;
	g_object_add_weak_pointer(G_OBJECT(machine), (gpointer *)&self->machine);
	self->machine_ids[0] = g_signal_connect(machine, "quest-started", G_CALLBACK(on_quest_started), self);
	self->machine_ids[1] = g_signal_connect(machine, "quest-ended", G_CALLBACK(on_quest_ended), self);
	self->machine_ids[2] = g_signal_connect(machine, "journal-changed", G_CALLBACK(on_journal_changed),
	                                        self);
	self->machine_ids[3] = g_signal_connect(machine, "task-changed", G_CALLBACK(on_task_changed), self);
}

LfQuestGuidance *
lf_quest_guidance_new(
	LfQuestMachine *machine,
	LfConfig       *config
){
	LfQuestGuidance *self;

	g_return_val_if_fail(LF_IS_QUEST_MACHINE(machine), NULL);
	g_return_val_if_fail(config == NULL || LF_IS_CONFIG(config), NULL);

	self = (LfQuestGuidance *)g_object_new(LF_TYPE_QUEST_GUIDANCE, NULL);
	if (config != NULL) {
		self->config = (LfConfig *)g_object_ref(config);
		self->config_id = g_signal_connect(config, "notify::quests-max-tracked",
		                                   G_CALLBACK(on_max_tracked), self);
		on_max_tracked(G_OBJECT(config), NULL, self);
	}
	set_machine(self, machine);
	return self;
}

LfQuestMachine *
lf_quest_guidance_get_machine(LfQuestGuidance *self)
{
	g_return_val_if_fail(LF_IS_QUEST_GUIDANCE(self), NULL);
	return self->machine;
}

/* --- tier --- */

LfQuestGuidanceTier
lf_quest_guidance_get_tier(LfQuestGuidance *self)
{
	LfQuestGuidanceTier tier;

	g_return_val_if_fail(LF_IS_QUEST_GUIDANCE(self), LF_QUEST_GUIDANCE_TIER_JOURNAL);

	if (self->tier >= 0)
		return (LfQuestGuidanceTier)self->tier;
	tier = LF_QUEST_GUIDANCE_TIER_JOURNAL;
	if (self->config != NULL)
		g_object_get(self->config, "quests-guidance", &tier, NULL);
	return tier;
}

void
lf_quest_guidance_set_character_tier(
	LfQuestGuidance *self,
	gint             tier
){
	g_return_if_fail(LF_IS_QUEST_GUIDANCE(self));

	if (tier < 0 || tier > (gint)LF_QUEST_GUIDANCE_TIER_EXACT)
		tier = -1;
	if (self->tier == tier)
		return;
	self->tier = tier;
	emit_changed(self);
}

gint
lf_quest_guidance_get_character_tier(LfQuestGuidance *self)
{
	g_return_val_if_fail(LF_IS_QUEST_GUIDANCE(self), -1);
	return self->tier;
}

/* --- objectives with the session world's sites --- */

/*
 * name_court:
 * A court objective (an individual's "when NPC is available") gets its
 * names from the session: the individual's FACTION.TXT name and the
 * location whose dungeon they stand in, then its words again.
 */
static void
name_court(
	LfQuestGuidance  *self,
	LfQuestObjective *o
){
	LfFactionTable *factions;
	LfMapsFile *maps;
	guint region;
	guint index;

	/* (a delivery to a story individual at court too: S0000004's reply
	 * back to Princess Morgiah; its target keeps the person's name) */
	if ((o->kind != LF_QUEST_OBJECTIVE_TALK_TO && o->kind != LF_QUEST_OBJECTIVE_DELIVER) ||
	    o->site.faction_id <= 0 || self->session == NULL)
		return;
	factions = lf_session_get_factions(self->session);
	if (o->kind == LF_QUEST_OBJECTIVE_TALK_TO && factions != NULL &&
	    lf_faction_table_get_name(factions, o->site.faction_id) != NULL) {
		g_free(o->target_name);
		o->target_name = g_strdup(lf_faction_table_get_name(factions, o->site.faction_id));
	}
	maps = lf_session_get_world(self->session) != NULL ? lf_world_get_maps(lf_session_get_world(self->session))
	                                                   : NULL;
	if (maps != NULL &&
	    lf_maps_file_find_location_at_map_pixel(maps, o->site.map_x, o->site.map_y, &region, &index, NULL)) {
		g_autoptr(LfLocation) location = NULL;

		location = lf_maps_file_get_location(maps, region, index, NULL);
		if (location != NULL) {
			o->site.region = (gint)region;
			o->site.location = (gint)index;
			g_free(o->site.location_name);
			o->site.location_name = g_strdup(lf_location_get_name(location));
			g_free(o->site.region_name);
			o->site.region_name = g_strdup(lf_location_get_region_name(location));
			g_free(o->site.name);
			o->site.name = g_strdup(lf_location_get_name(location));
		}
	}
	g_clear_pointer(&o->text, g_free);
	word_objective(o);
}

GPtrArray *
lf_quest_guidance_get_objectives(
	LfQuestGuidance *self,
	guint64          uid
){
	GPtrArray *objectives;
	LfQuestSessionWorld *world;
	LfQuest *quest;
	guint i;

	g_return_val_if_fail(LF_IS_QUEST_GUIDANCE(self), NULL);

	/* a source's run: the objectives of its log row */
	if (source_range(uid)) {
		g_autoptr(LfQuestLogItem) row = NULL;
		LfQuestObjectiveSource *source;

		objectives = g_ptr_array_new_with_free_func((GDestroyNotify)lf_quest_objective_free);
		source = source_for(self, uid);
		row = source != NULL ? lf_quest_objective_source_get_log_item(source, uid) : NULL;
		for (i = 0; row != NULL && i < row->objectives->len; i++)
			g_ptr_array_add(objectives,
			                lf_quest_objective_copy((const LfQuestObjective *)g_ptr_array_index(row->objectives, i)));
		return objectives;
	}
	if (self->machine == NULL)
		return g_ptr_array_new_with_free_func((GDestroyNotify)lf_quest_objective_free);
	objectives = collect(self->machine, uid, self->reached);
	world = self->session != NULL ? lf_session_get_quest_world(self->session) : NULL;
	quest = lf_quest_machine_get_quest(self->machine, uid);
	if (world == NULL || quest == NULL)
		return objectives;

	/* the quest world knows where it actually put persons, items and foes */
	for (i = 0; i < objectives->len; i++) {
		LfQuestObjective *o;
		const LfQuestBinding *better;
		gint resource;
		guint p;

		o = (LfQuestObjective *)g_ptr_array_index(objectives, i);
		if (o->resource == NULL) {
			name_court(self, o);
			continue;
		}
		/* a delivery to an individual at court (placed_site()'s court) */
		if (o->kind == LF_QUEST_OBJECTIVE_DELIVER && o->site.faction_id > 0 &&
		    o->site.site_kind == LF_QUEST_SITE_DUNGEON && o->site.location_name == NULL) {
			name_court(self, o);
			continue;
		}
		resource = lf_quest_find_resource(quest, o->resource);
		if (resource < 0)
			continue;
		better = NULL;
		switch (lf_quest_get_resource(quest, (guint)resource)->kind) {
		case LF_QUEST_RESOURCE_PERSON: {
			LfQswPerson *person;

			person = lf_qsw_find_person(world, uid, (guint)resource);
			if (person != NULL && person->site.site_kind != LF_QUEST_SITE_NONE)
				better = &person->site;
			break;
		}
		case LF_QUEST_RESOURCE_ITEM:
		case LF_QUEST_RESOURCE_FOE:
			for (p = 0; p < world->placements->len; p++) {
				LfQswPlacement *placement;

				placement = (LfQswPlacement *)g_ptr_array_index(world->placements, p);
				if (placement->uid == uid && placement->resource == (guint)resource)
					better = &placement->site;
			}
			break;
		default:
			break;
		}
		if (better == NULL)
			continue;
		{
			LfQuestBinding names;

			/* M24: a placement restored from a save carries the site's
			 * numbers only: the names come from the quest's own binding
			 * of the same pixel (S0000013's "Find Parchment" lost "at The
			 * Tristyrick Academy" on a load, and the walk to "?" failed
			 * until the chapter's clock ran out) */
			lf_quest_binding_init(&names, NULL);
			binding_copy_into(&names, &o->site);
			lf_quest_binding_clear(&o->site);
			binding_copy_into(&o->site, better);
			if (o->site.name == NULL && o->site.location_name == NULL && names.map_x == o->site.map_x &&
			    names.map_y == o->site.map_y) {
				o->site.name = g_strdup(names.name);
				o->site.location_name = g_strdup(names.location_name);
				o->site.place_name = g_strdup(names.place_name);
				o->site.region_name = g_strdup(names.region_name);
			}
			lf_quest_binding_clear(&names);
		}
		g_clear_pointer(&o->text, g_free);
		word_objective(o);
	}
	return objectives;
}

/* --- the log --- */

/* the first objective with a site */
static const LfQuestObjective *
first_sited(GPtrArray *objectives)
{
	guint i;

	for (i = 0; objectives != NULL && i < objectives->len; i++) {
		const LfQuestObjective *o;

		o = (const LfQuestObjective *)g_ptr_array_index(objectives, i);
		if (o->site.site_kind != LF_QUEST_SITE_NONE)
			return o;
	}
	return NULL;
}

static LfQuestLogItem *
make_item(
	LfQuestGuidance *self,
	guint64          uid
){
	g_autofree gchar *id = NULL;
	const LfQuestObjective *sited;
	LfQuestLogItem *item;
	LfQuest *quest;

	/* a source's run: its own row, tracked as the tracker says */
	if (source_range(uid)) {
		LfQuestObjectiveSource *source;

		source = source_for(self, uid);
		item = source != NULL ? lf_quest_objective_source_get_log_item(source, uid) : NULL;
		if (item != NULL) {
			id = uid_id(uid);
			item->uid = uid;
			item->tracked = lrg_quest_tracker_is_tracked(self->tracker, id);
			item->abandoned = FALSE;
			if (item->objectives == NULL)
				item->objectives = g_ptr_array_new_with_free_func((GDestroyNotify)lf_quest_objective_free);
		}
		return item;
	}
	quest = lf_quest_machine_get_quest(self->machine, uid);
	item = g_new0(LfQuestLogItem, 1);
	item->uid = uid;
	item->quest = g_strdup(quest != NULL ? lf_quest_get_name(quest) : "");
	item->journal = latest_journal(self, uid);
	item->title = quest_title(self, uid, item->journal);
	item->objectives = lf_quest_guidance_get_objectives(self, uid);
	sited = first_sited(item->objectives);
	item->zone = g_strdup(sited != NULL && sited->site.region_name != NULL &&
	                      sited->site.region_name[0] != '\0'
	                      ? sited->site.region_name : "Elsewhere");
	id = uid_id(uid);
	item->tracked = lrg_quest_tracker_is_tracked(self->tracker, id);
	item->abandoned = abandoned_index(self, uid) >= 0;
	item->started = lf_quest_machine_get_start_time(self->machine, uid);
	item->deadline = run_deadline(self, uid, NULL);
	return item;
}

LfQuestLogItem *
lf_quest_guidance_get_log_item(
	LfQuestGuidance *self,
	guint64          uid
){
	g_return_val_if_fail(LF_IS_QUEST_GUIDANCE(self), NULL);

	if (source_range(uid))
		return source_for(self, uid) != NULL ? make_item(self, uid) : NULL;
	if (self->machine == NULL)
		return NULL;
	if (abandoned_index(self, uid) < 0 && !in_log(self, uid))
		return NULL;
	if (!run_active(self, uid))
		return NULL;
	return make_item(self, uid);
}

/* every search word occurs in the row (case folded) */
static gboolean
item_matches(
	const LfQuestLogItem *item,
	gchar               **words
){
	g_autoptr(GString) hay = NULL;
	g_autofree gchar *folded = NULL;
	guint i;

	if (words == NULL || words[0] == NULL)
		return TRUE;
	hay = g_string_new(NULL);
	g_string_append_printf(hay, "%s\n%s\n%s\n%s\n", item->title != NULL ? item->title : "",
	                       item->zone != NULL ? item->zone : "",
	                       item->journal != NULL ? item->journal : "", item->quest);
	for (i = 0; i < item->objectives->len; i++)
		g_string_append_printf(hay, "%s\n",
		                       ((const LfQuestObjective *)g_ptr_array_index(item->objectives, i))->text);
	folded = g_utf8_casefold(hay->str, -1);
	for (i = 0; words[i] != NULL; i++) {
		if (words[i][0] != '\0' && strstr(folded, words[i]) == NULL)
			return FALSE;
	}
	return TRUE;
}

static gint
compare_titles(
	const LfQuestLogItem *a,
	const LfQuestLogItem *b
){
	gint c;

	c = g_utf8_collate(a->title != NULL ? a->title : "", b->title != NULL ? b->title : "");
	if (c != 0)
		return c;
	return a->uid < b->uid ? -1 : (a->uid > b->uid ? 1 : 0);
}

static gint
compare_items(
	gconstpointer pa,
	gconstpointer pb,
	gpointer      user_data
){
	const LfQuestLogItem *a;
	const LfQuestLogItem *b;
	gint c;

	a = *(const LfQuestLogItem * const *)pa;
	b = *(const LfQuestLogItem * const *)pb;
	switch ((LfQuestLogSort)GPOINTER_TO_INT(user_data)) {
	case LF_QUEST_LOG_SORT_ZONE:
		c = g_utf8_collate(a->zone, b->zone);
		return c != 0 ? c : compare_titles(a, b);
	case LF_QUEST_LOG_SORT_STARTED:
		if (a->started != b->started)
			return a->started < b->started ? -1 : 1;
		return a->uid < b->uid ? -1 : (a->uid > b->uid ? 1 : 0);
	case LF_QUEST_LOG_SORT_DEADLINE:
		if ((a->deadline < 0) != (b->deadline < 0))
			return a->deadline < 0 ? 1 : -1;
		if (a->deadline != b->deadline)
			return a->deadline < b->deadline ? -1 : 1;
		return compare_titles(a, b);
	case LF_QUEST_LOG_SORT_NAME:
	default:
		return compare_titles(a, b);
	}
}

GPtrArray *
lf_quest_guidance_list(
	LfQuestGuidance  *self,
	LfQuestLogFilter  filter,
	LfQuestLogSort    sort,
	const gchar      *search
){
	g_autofree guint64 *uids = NULL;
	g_auto(GStrv) words = NULL;
	GPtrArray *rows;
	guint n_uids;
	guint i;

	g_return_val_if_fail(LF_IS_QUEST_GUIDANCE(self), NULL);

	rows = g_ptr_array_new_with_free_func((GDestroyNotify)lf_quest_log_item_free);
	if (search != NULL && search[0] != '\0') {
		g_autofree gchar *folded = NULL;

		folded = g_utf8_casefold(search, -1);
		words = g_strsplit_set(g_strstrip(folded), " \t", -1);
	}
	/* the machine's runs, then every source's (never abandoned) */
	if (self->machine != NULL) {
		uids = lf_quest_machine_get_quest_uids(self->machine, &n_uids);
	} else {
		uids = g_new0(guint64, 1);
		n_uids = 0;
	}
	for (i = 0; i < self->sources->len; i++) {
		g_autofree guint64 *more = NULL;
		guint n_more;

		more = lf_quest_objective_source_list_uids(
			(LfQuestObjectiveSource *)g_ptr_array_index(self->sources, i), &n_more);
		if (n_more == 0)
			continue;
		uids = g_renew(guint64, uids, n_uids + n_more);
		memcpy(uids + n_uids, more, sizeof(guint64) * n_more);
		n_uids += n_more;
	}
	for (i = 0; i < n_uids; i++) {
		LfQuestLogItem *item;
		gboolean abandoned;

		abandoned = abandoned_index(self, uids[i]) >= 0;
		if (!run_active(self, uids[i]) || (!abandoned && !in_log(self, uids[i])))
			continue;
		switch (filter) {
		case LF_QUEST_LOG_FILTER_ACTIVE:
			if (abandoned)
				continue;
			break;
		case LF_QUEST_LOG_FILTER_ABANDONED:
			if (!abandoned)
				continue;
			break;
		case LF_QUEST_LOG_FILTER_TRACKED:
			if (!lf_quest_guidance_is_tracked(self, uids[i]))
				continue;
			break;
		case LF_QUEST_LOG_FILTER_ALL:
		default:
			break;
		}
		item = make_item(self, uids[i]);
		if (item == NULL)
			continue;
		if (!item_matches(item, words)) {
			lf_quest_log_item_free(item);
			continue;
		}
		g_ptr_array_add(rows, item);
	}
	g_ptr_array_sort_with_data(rows, compare_items, GINT_TO_POINTER((gint)sort));
	return rows;
}

/* --- tracking --- */

gboolean
lf_quest_guidance_set_tracked(
	LfQuestGuidance *self,
	guint64          uid,
	gboolean         tracked
){
	g_autofree gchar *id = NULL;
	gboolean changed;

	g_return_val_if_fail(LF_IS_QUEST_GUIDANCE(self), FALSE);

	id = uid_id(uid);
	if (tracked && (abandoned_index(self, uid) >= 0 || !in_log(self, uid)))
		return FALSE;
	changed = lrg_quest_tracker_set_tracked(self->tracker, id, tracked);
	if (changed) {
		emit_tracked(self, uid, tracked);
		emit_changed(self);
	}
	return changed;
}

gboolean
lf_quest_guidance_is_tracked(
	LfQuestGuidance *self,
	guint64          uid
){
	g_autofree gchar *id = NULL;

	g_return_val_if_fail(LF_IS_QUEST_GUIDANCE(self), FALSE);

	id = uid_id(uid);
	return lrg_quest_tracker_is_tracked(self->tracker, id);
}

guint64 *
lf_quest_guidance_get_tracked(
	LfQuestGuidance *self,
	guint           *n_tracked
){
	g_auto(GStrv) ids = NULL;
	guint64 *out;
	guint n;
	guint i;

	g_return_val_if_fail(LF_IS_QUEST_GUIDANCE(self), NULL);
	g_return_val_if_fail(n_tracked != NULL, NULL);

	ids = lrg_quest_tracker_get_ids(self->tracker);
	n = g_strv_length(ids);
	out = g_new0(guint64, MAX(n, 1));
	for (i = 0; i < n; i++)
		out[i] = g_ascii_strtoull(ids[i], NULL, 10);
	*n_tracked = n;
	return out;
}

gboolean
lf_quest_guidance_set_focus(
	LfQuestGuidance *self,
	guint64          uid
){
	g_autofree gchar *id = NULL;

	g_return_val_if_fail(LF_IS_QUEST_GUIDANCE(self), FALSE);

	id = uid_id(uid);
	if (!lrg_quest_tracker_is_tracked(self->tracker, id)) {
		/* a full tracker gives up its last quest for the new focus */
		if (lrg_quest_tracker_get_count(self->tracker) >= lrg_quest_tracker_get_max_tracked(self->tracker)) {
			g_auto(GStrv) ids = lrg_quest_tracker_get_ids(self->tracker);
			guint n = g_strv_length(ids);

			if (n > 0 && in_log(self, uid) && abandoned_index(self, uid) < 0)
				lf_quest_guidance_set_tracked(self, g_ascii_strtoull(ids[n - 1], NULL, 10), FALSE);
		}
		if (!lf_quest_guidance_set_tracked(self, uid, TRUE))
			return FALSE;
	}
	/* already the focus (a script asking every tick): nothing changes,
	 * and the planned path is kept */
	{
		g_auto(GStrv) ids = lrg_quest_tracker_get_ids(self->tracker);

		if (ids != NULL && ids[0] != NULL && g_strcmp0(ids[0], id) == 0)
			return TRUE;
	}
	lrg_quest_tracker_move(self->tracker, id, 0);
	emit_changed(self);
	return TRUE;
}

/* --- abandon and reclaim --- */

gboolean
lf_quest_guidance_abandon(
	LfQuestGuidance  *self,
	guint64           uid,
	GError          **error
){
	LfQuest *quest;
	g_autofree gchar *id = NULL;
	guint64 value;

	g_return_val_if_fail(LF_IS_QUEST_GUIDANCE(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	/* a source's run ends on its own terms (a world quest's timer) */
	if (source_range(uid)) {
		if (source_for(self, uid) == NULL)
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no running quest %" G_GUINT64_FORMAT, uid);
		else
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED,
			            "quest %" G_GUINT64_FORMAT " is not a journal quest and cannot be abandoned", uid);
		return FALSE;
	}
	quest = self->machine != NULL ? lf_quest_machine_get_quest(self->machine, uid) : NULL;
	if (quest == NULL || !run_active(self, uid)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no running quest %" G_GUINT64_FORMAT, uid);
		return FALSE;
	}
	if (abandoned_index(self, uid) >= 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "%s is abandoned already",
		            lf_quest_get_name(quest));
		return FALSE;
	}
	if (!in_log(self, uid)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "%s is not in the quest log",
		            lf_quest_get_name(quest));
		return FALSE;
	}
	if (lf_main_quest_is_story_quest(lf_quest_get_name(quest)) ||
	    lf_main_quest_is_protected_quest(lf_quest_get_name(quest))) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED,
		            "%s is part of the main quest and cannot be abandoned", lf_quest_get_name(quest));
		return FALSE;
	}
	if (!abandon_allowed(self, uid, TRUE)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "abandoning %s was refused",
		            lf_quest_get_name(quest));
		return FALSE;
	}
	if (!lf_quest_machine_set_suspended(self->machine, uid, TRUE)) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "%s cannot be set aside",
		            lf_quest_get_name(quest));
		return FALSE;
	}
	id = uid_id(uid);
	if (lrg_quest_tracker_untrack(self->tracker, id))
		emit_tracked(self, uid, FALSE);
	value = uid;
	g_array_append_val(self->abandoned, value);
	emit_changed(self);
	return TRUE;
}

gboolean
lf_quest_guidance_reclaim(
	LfQuestGuidance  *self,
	guint64           uid,
	GError          **error
){
	gint index;

	g_return_val_if_fail(LF_IS_QUEST_GUIDANCE(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	index = abandoned_index(self, uid);
	if (index < 0 || !run_active(self, uid)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		            "quest %" G_GUINT64_FORMAT " is not abandoned", uid);
		return FALSE;
	}
	if (!abandon_allowed(self, uid, FALSE)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "reclaiming quest %" G_GUINT64_FORMAT
		            " was refused", uid);
		return FALSE;
	}
	g_array_remove_index(self->abandoned, (guint)index);
	lf_quest_machine_set_suspended(self->machine, uid, FALSE);
	if (config_bool(self, "quests-auto-track", TRUE))
		lf_quest_guidance_set_tracked(self, uid, TRUE);
	emit_changed(self);
	return TRUE;
}

gboolean
lf_quest_guidance_is_abandoned(
	LfQuestGuidance *self,
	guint64          uid
){
	g_return_val_if_fail(LF_IS_QUEST_GUIDANCE(self), FALSE);
	return abandoned_index(self, uid) >= 0;
}

/* ------------------------------------------------------------------ */
/* the world: where things are                                          */
/* ------------------------------------------------------------------ */

static gboolean
same_pixel(
	LfWorld              *world,
	const LfQuestBinding *site
){
	gint x;
	gint y;

	return lf_world_get_map_pixel(world, &x, &y) && x == site->map_x && y == site->map_y;
}

/* a point of the pixel scene's space (door centres are relative to it) */
static gboolean
pixel_scene(
	LfWorld   *world,
	gint       map_x,
	gint       map_y,
	LfScene  **out_scene,
	gfloat    *out_origin
){
	LfOverworld *overworld;

	overworld = lf_world_get_overworld(world);
	if (overworld == NULL)
		return FALSE;
	*out_scene = lf_overworld_get_pixel_scene(overworld, map_x, map_y);
	return *out_scene != NULL &&
	       lf_overworld_get_pixel_scene_origin(overworld, map_x, map_y, out_origin);
}

/* the exterior door of the site's building, engine space */
static gboolean
building_door(
	LfQuestGuidance      *self,
	const LfQuestBinding *site,
	gfloat               *out
){
	LfWorld *world;
	LfScene *scene;
	LfSceneObject *door;
	LfBuildingKey key;
	gfloat origin[3];
	gfloat centre[3];
	gfloat normal[3];
	guint bx;
	guint by;
	guint record;

	world = lf_session_get_world(self->session);
	if (site->building < 0 || !pixel_scene(world, site->map_x, site->map_y, &scene, origin))
		return FALSE;
	lf_building_directory_split_key(site->building, &bx, &by, &record);
	key.block_x = bx;
	key.block_y = by;
	key.record = record;
	key.door_index = 0;
	door = lf_scene_find_building_door(scene, &key, TRUE);
	if (door != NULL && lf_scene_object_get_static_door_world(door, centre, normal)) {
		out[0] = origin[0] + centre[0];
		out[1] = origin[1] + centre[1];
		out[2] = origin[2] + centre[2];
		return TRUE;
	}

	/* no door object (a test town): the building's centre from the directory */
	if (lf_session_get_buildings(self->session) != NULL) {
		const LfBuildingInfo *info;

		info = lf_building_directory_lookup(lf_session_get_buildings(self->session), site->building);
		if (info != NULL) {
			memcpy(out, info->position, sizeof(info->position));
			return TRUE;
		}
	}
	return FALSE;
}

/* the dungeon entrance of a location's pixel, engine space */
static gboolean
dungeon_entrance(
	LfQuestGuidance      *self,
	const LfQuestBinding *site,
	gfloat               *out
){
	LfWorld *world;
	LfScene *scene;
	LfSceneObject *door;
	gfloat origin[3];
	gfloat centre[3];
	gfloat normal[3];
	gfloat here[3];

	world = lf_session_get_world(self->session);
	if (!pixel_scene(world, site->map_x, site->map_y, &scene, origin))
		return FALSE;
	lf_session_get_player_position(self->session, here);
	here[0] -= origin[0];
	here[1] -= origin[1];
	here[2] -= origin[2];
	door = lf_scene_find_closest_static_door(scene, here, (gint)LF_STATIC_DOOR_TYPE_DUNGEON_ENTRANCE);
	if (door == NULL || !lf_scene_object_get_static_door_world(door, centre, normal))
		return FALSE;
	out[0] = origin[0] + centre[0];
	out[1] = origin[1] + centre[1];
	out[2] = origin[2] + centre[2];
	return TRUE;
}

/* the middle of map pixel (@map_x, @map_y) (its start marker when loaded), engine space */
static gboolean
pixel_centre(
	LfQuestGuidance *self,
	gint             map_x,
	gint             map_y,
	gfloat          *out
){
	LfWorld *world;
	LfOverworld *overworld;
	gint world_x;
	gint world_z;
	gfloat height;
	gfloat feet[3];

	world = lf_session_get_world(self->session);
	overworld = lf_world_get_overworld(world);
	if (overworld == NULL || map_x < 0 || map_y < 0)
		return FALSE;
	if (lf_overworld_get_map_pixel_start(overworld, map_x, map_y, out))
		return TRUE;
	lf_map_coords_map_pixel_to_world_coord(map_x, map_y, &world_x, &world_z);
	lf_streaming_plan_world_to_engine(lf_overworld_get_streaming_plan(overworld),
	                                  (gdouble)world_x + (gdouble)LF_WORLD_MAP_TERRAIN_DIM * 0.5,
	                                  (gdouble)world_z + (gdouble)LF_WORLD_MAP_TERRAIN_DIM * 0.5, out);
	lf_session_get_player_position(self->session, feet);
	out[1] = feet[1];
	if (lf_overworld_get_ground_height(overworld, out[0], out[2], &height))
		out[1] = height;
	return TRUE;
}

/* the middle of a location's map pixel, engine space */
static gboolean
location_point(
	LfQuestGuidance      *self,
	const LfQuestBinding *site,
	gfloat               *out
){
	return pixel_centre(self, site->map_x, site->map_y, out);
}

/*
 * travel_point:
 * The point the travel step heads for: the centre of the next map pixel
 * of the roads' route (lf_road_network_find_route() through
 * lf_journey_get_roads()) from the player's pixel to the site's, so the
 * waypoint follows the road network and not the crow's flight.  The
 * route is kept while the player's pixel stays on it.  Without a road
 * network, a route (water) or a loaded overworld the site's own pixel
 * centre is returned and @out_left is -1.
 */
static gboolean
travel_point(
	LfQuestGuidance      *self,
	const LfQuestBinding *site,
	gfloat               *out,
	gint                 *out_left,
	gboolean             *out_road
){
	LfJourney *journey;
	LfRoadNetwork *roads;
	gint px;
	gint py;
	guint i;
	guint here;
	guint length;
	gint nx;
	gint ny;

	*out_left = -1;
	*out_road = FALSE;
	journey = lf_journey_get_for_session(self->session);
	if (journey == NULL || !lf_world_get_map_pixel(lf_session_get_world(self->session), &px, &py))
		return location_point(self, site, out);
	roads = lf_journey_get_roads(journey);
	if (roads == NULL && !self->roads_tried) {
		g_autoptr(GError) error = NULL;

		/* built or read from the cache once; a missing WOODS.WLD leaves the crow's flight */
		self->roads_tried = TRUE;
		roads = lf_journey_ensure_roads(journey, &error);
	}
	if (roads == NULL)
		return location_point(self, site, out);

	/* --- the route: kept while the player's pixel is on it and the goal stays --- */
	here = G_MAXUINT;
	if (self->route != NULL && self->route_to[0] == site->map_x && self->route_to[1] == site->map_y) {
		length = lf_road_route_get_length(self->route);
		for (i = 0; i < length; i++) {
			lf_road_route_get_point(self->route, i, &nx, &ny);
			if (nx == px && ny == py) {
				here = i;
				break;
			}
		}
	}
	/* a search that found no route (across the sea) is not run again
	 * from the same pixel to the same goal: it is dear, and the guidance
	 * asks every tick */
	if (here == G_MAXUINT && self->route == NULL && self->no_route[0] == px && self->no_route[1] == py &&
	    self->no_route[2] == site->map_x && self->no_route[3] == site->map_y)
		return location_point(self, site, out);
	if (here == G_MAXUINT) {
		g_autoptr(GError) error = NULL;

		g_clear_pointer(&self->route, lf_road_route_unref);
		self->route = lf_road_network_find_route(roads, px, py, site->map_x, site->map_y, &error);
		self->route_to[0] = site->map_x;
		self->route_to[1] = site->map_y;
		here = 0;
		if (self->route == NULL) {
			self->no_route[0] = px;
			self->no_route[1] = py;
			self->no_route[2] = site->map_x;
			self->no_route[3] = site->map_y;
			return location_point(self, site, out);
		}
	}

	/* --- the next pixel after the player's --- */
	length = lf_road_route_get_length(self->route);
	if (here + 1 >= length)
		return location_point(self, site, out);
	*out_road = lf_road_route_get_point(self->route, here + 1, &nx, &ny) != LF_ROAD_KIND_NONE;
	*out_left = (gint)(length - 1 - here);
	return pixel_centre(self, nx, ny, out);
}

/* the exit door of the building or dungeon the player is in */
static gboolean
exit_door(
	LfQuestGuidance *self,
	gfloat          *out
){
	LfWorld *world;
	LfScene *scene;
	LfSceneObject *door;
	gfloat feet[3];
	gfloat normal[3];

	world = lf_session_get_world(self->session);
	scene = lf_world_get_scene(world);
	if (scene == NULL)
		return FALSE;
	lf_session_get_player_position(self->session, feet);
	door = lf_scene_find_closest_static_door(scene, feet,
		lf_world_get_space(world) == LF_SPACE_DUNGEON ? (gint)LF_STATIC_DOOR_TYPE_DUNGEON_EXIT : -1);
	if (door == NULL)
		door = lf_scene_find_closest_static_door(scene, feet, -1);
	return door != NULL && lf_scene_object_get_static_door_world(door, out, normal);
}

/* the living NPC of a story individual's faction in the active space */
static gboolean
individual_point(
	LfQuestGuidance *self,
	gint             faction_id,
	gfloat          *out
){
	LfNpcManager *npcs;
	guint i;

	npcs = lf_session_get_npcs(self->session);
	for (i = 0; npcs != NULL && i < lf_npc_manager_get_count(npcs); i++) {
		LfNpc *npc;

		npc = lf_npc_manager_get_npc(npcs, i);
		if (!lf_npc_is_dead(npc) && lf_npc_get_faction_id(npc) == faction_id) {
			lf_npc_get_position(npc, out);
			return TRUE;
		}
	}
	return FALSE;
}

/* where the objective's person, item or foe is in the active space */
static gboolean
target_point(
	LfQuestGuidance        *self,
	const LfQuestObjective *o,
	gfloat                 *out
){
	LfQuestSessionWorld *world;
	LfQuest *quest;
	gint resource;
	const LfQuestResource *r;
	gfloat feet[3];

	/* a source's run: the source knows where its target stands */
	if (source_range(o->uid)) {
		LfQuestObjectiveSource *source;

		source = source_for(self, o->uid);
		return source != NULL && lf_quest_objective_source_get_target(source, o->uid, o, out);
	}
	world = lf_session_get_quest_world(self->session);
	quest = lf_quest_machine_get_quest(self->machine, o->uid);
	if (o->resource == NULL && o->site.faction_id > 0)
		return individual_point(self, o->site.faction_id, out);
	/* M24: a person at court (never placed): the layout's NPC of their
	 * faction (S0000004's Princess Morgiah, delivered to) */
	if (o->site.faction_id > 0 && o->site.site_kind == LF_QUEST_SITE_DUNGEON &&
	    individual_point(self, o->site.faction_id, out))
		return TRUE;
	if (world == NULL || quest == NULL || o->resource == NULL)
		return FALSE;
	resource = lf_quest_find_resource(quest, o->resource);
	if (resource < 0)
		return FALSE;
	r = lf_quest_get_resource(quest, (guint)resource);
	lf_session_get_player_position(self->session, feet);

	switch (r->kind) {
	case LF_QUEST_RESOURCE_PERSON: {
		LfQswPerson *person;
		LfNpcManager *npcs;
		LfNpc *npc;

		person = lf_qsw_find_person(world, o->uid, (guint)resource);
		npcs = lf_session_get_npcs(self->session);
		if (person == NULL || person->npc == NULL || npcs == NULL)
			return FALSE;
		npc = lf_npc_manager_find(npcs, lf_npc_get_load_id(person->npc));
		if (npc == NULL || lf_npc_is_dead(npc))
			return FALSE;
		lf_npc_get_position(npc, out);
		return TRUE;
	}
	case LF_QUEST_RESOURCE_ITEM: {
		g_autofree gchar *key = NULL;
		LfLootSystem *loot;
		LfContainer *container;
		guint64 *item_uid;
		guint i;

		loot = lf_session_get_loot(self->session);
		if (loot == NULL)
			return FALSE;
		container = lf_loot_system_find(loot, LF_QUEST_ITEM_LOAD_ID(o->uid, (guint)resource));
		key = g_strdup_printf("%" G_GUINT64_FORMAT ":%d", o->uid, resource);
		item_uid = (guint64 *)g_hash_table_lookup(world->items, key);
		for (i = 0; container == NULL && item_uid != NULL && i < lf_loot_system_get_count(loot); i++) {
			LfContainer *c;

			c = lf_loot_system_get_container(loot, i);
			if (lf_item_collection_find(lf_container_get_items(c), *item_uid) != NULL)
				container = c;
		}
		if (container == NULL)
			return FALSE;
		lf_container_get_position(container, out);
		return TRUE;
	}
	case LF_QUEST_RESOURCE_FOE: {
		LfEntityManager *entities;
		gfloat best;
		gboolean found;
		guint i;

		entities = lf_session_get_entities(self->session);
		found = FALSE;
		best = G_MAXFLOAT;
		for (i = 0; entities != NULL && i < lf_entity_manager_get_count(entities); i++) {
			LfEntity *entity;
			guint64 foe_uid;
			guint foe;
			gfloat where[3];
			gfloat d;

			entity = lf_entity_manager_get_entity(entities, i);
			if (lf_entity_is_dead(entity) ||
			    !lf_quest_session_world_find_foe(world, lf_entity_get_load_id(entity), &foe_uid, &foe) ||
			    foe_uid != o->uid || foe != (guint)resource)
				continue;
			lf_entity_get_position(entity, where);
			d = (where[0] - feet[0]) * (where[0] - feet[0]) + (where[2] - feet[2]) * (where[2] - feet[2]);
			if (d < best) {
				best = d;
				memcpy(out, where, sizeof(where));
				found = TRUE;
			}
		}
		return found;
	}
	default:
		return FALSE;
	}
}

/* what the walk grid's door links ask (door_links()) */
typedef struct {
	LfScene        *scene;
	LfActionSystem *actions;   /* nullable */
} DoorQuery;

/* the walk grid's door links: action doors the walker can open (a door
 * magically held is a wall; a lesser lock is picked or bashed) and action
 * objects it uses to pass (a moving wall) */
static gboolean
door_links(
	guint64  load_id,
	gpointer user_data
){
	DoorQuery *query;
	LfSceneObject *object;

	query = (DoorQuery *)user_data;
	object = lf_scene_find_object(query->scene, load_id);
	if (object != NULL && lf_scene_object_get_kind(object) == LF_SCENE_OBJECT_KIND_ACTION)
		return TRUE;
	if (object == NULL || lf_scene_object_get_kind(object) != LF_SCENE_OBJECT_KIND_DOOR)
		return FALSE;
	/* M24: as the agent walks (lf-agent.c door_links()): a lock below the
	 * magic hold is picked or bashed, so the way goes through it */
	return query->actions == NULL || lf_action_system_is_open(query->actions, object) ||
	       lf_action_system_get_door_lock(query->actions, object) < LF_ACTION_DOOR_MAGIC_LOCK;
}

static gfloat
flat_distance(
	const gfloat *a,
	const gfloat *b
){
	return sqrtf((a[0] - b[0]) * (a[0] - b[0]) + (a[2] - b[2]) * (a[2] - b[2]));
}

/* flat distance from @point to the nearest point of the corner chain */
static gfloat
chain_distance(
	const gfloat *points,
	guint         n_floats,
	const gfloat *point
){
	gfloat best;
	guint i;

	best = G_MAXFLOAT;
	for (i = 0; i + 2 < n_floats; i += 3) {
		gfloat ax = points[i];
		gfloat az = points[i + 2];
		gfloat bx = i + 5 < n_floats ? points[i + 3] : ax;
		gfloat bz = i + 5 < n_floats ? points[i + 5] : az;
		gfloat dx = bx - ax;
		gfloat dz = bz - az;
		gfloat len2 = dx * dx + dz * dz;
		gfloat t = len2 > 0.0f ? ((point[0] - ax) * dx + (point[2] - az) * dz) / len2 : 0.0f;
		gfloat cx;
		gfloat cz;

		t = CLAMP(t, 0.0f, 1.0f);
		cx = ax + dx * t;
		cz = az + dz * t;
		best = MIN(best, hypotf(point[0] - cx, point[2] - cz));
	}
	return best;
}

/* a new exterior plan from @feet to @goal, replacing the kept one */
static void
exterior_plan(
	LfQuestGuidance  *self,
	LfCollisionWorld *collision,
	const gchar      *space,
	gint64            now,
	const gfloat     *feet,
	const gfloat     *goal
){
	path_clear(&self->path);
	self->path.valid = TRUE;
	self->path.space = g_strdup(space);
	self->path.stamp = now;
	memcpy(self->path.start, feet, sizeof(gfloat) * 3);
	memcpy(self->path.goal, goal, sizeof(gfloat) * 3);
	self->path.points = lf_exterior_path_plan(collision, feet, goal, &self->path.n_floats, NULL);
}

/*
 * exterior_corner:
 * Outside, the next corner of the exterior planner's path
 * (lf_exterior_path_plan()) from the player to @goal; the goal itself
 * when it is near, when the exterior has no collision world or no
 * ground.  The path is kept while the player stays near it and the goal
 * stays (a walker is not re-planned every metre: planning is the dear
 * part), and for EXT_PATH_AGE_US at most.
 */
static void
exterior_corner(
	LfQuestGuidance *self,
	const gfloat    *goal,
	gfloat          *out
){
	g_autofree gchar *space = NULL;
	LfWorld *world;
	LfCollisionWorld *collision;
	gfloat feet[3];
	gint64 now;
	guint i;

	world = lf_session_get_world(self->session);
	collision = lf_world_get_collision(world);
	lf_session_get_player_position(self->session, feet);
	memcpy(out, goal, sizeof(gfloat) * 3);
	if (collision == NULL || flat_distance(feet, goal) <= EXT_PATH_NEAR)
		return;
	space = lf_world_get_space_key(world);
	now = g_get_monotonic_time();
	if (!self->path.valid || g_strcmp0(self->path.space, space) != 0 ||
	    flat_distance(self->path.goal, goal) > PATH_GOAL_SLACK * 4.0f ||
	    now - self->path.stamp > EXT_PATH_AGE_US ||
	    (self->path.points != NULL &&
	     chain_distance(self->path.points, self->path.n_floats, feet) > EXT_PATH_STRAY)) {
		exterior_plan(self, collision, space, now, feet, goal);
	}
	if (self->path.points == NULL)
		return;

	/* --- from the corner nearest the player on: the first not reached;
	 * a corner passed stays passed (lf_exterior_path_next_corner()) --- */
	i = lf_exterior_path_next_corner(self->path.points, self->path.n_floats, feet,
	                                 EXT_CORNER_REACHED, &self->path.reached);
	/* M22 integration: plan again from where the walker stands when a
	 * kept plan's next corner is over its head (from another level: the
	 * planner keeps every corner on the feet's level), or when its last
	 * corner is reached short of the goal (a far goal clamped into the
	 * planner's grid, a door behind a wall: the next plan goes on), not
	 * only when the plan grows old */
	if (now - self->path.stamp > EXT_PATH_REPLAN_US &&
	    (self->path.points[i + 1] - feet[1] > EXT_CORNER_ABOVE ||
	     (i + 3 >= self->path.n_floats &&
	      flat_distance(feet, &self->path.points[i]) <= EXT_CORNER_REACHED &&
	      flat_distance(feet, goal) > EXT_PATH_NEAR))) {
		exterior_plan(self, collision, space, now, feet, goal);
		if (self->path.points == NULL)
			return;
		i = lf_exterior_path_next_corner(self->path.points, self->path.n_floats, feet,
		                                 EXT_CORNER_REACHED, &self->path.reached);
	}
	memcpy(out, &self->path.points[i], sizeof(gfloat) * 3);
}

/*
 * path_corner:
 * Inside (a dungeon, an interior), the next corner of the walk grid's
 * path from the player to @goal, through doors and over the levels; the
 * goal itself when there is no grid or no path.  The path is kept while
 * the player stays near where it was asked from and the goal stays.
 */
static void
path_corner(
	LfQuestGuidance *self,
	const gfloat    *goal,
	gfloat          *out
){
	g_autofree gchar *space = NULL;
	LfWorld *world;
	LfNavigator *grid;
	gfloat feet[3];
	guint i;

	memcpy(out, goal, sizeof(gfloat) * 3);
	world = lf_session_get_world(self->session);
	if (lf_world_get_space(world) == LF_SPACE_EXTERIOR) {
		exterior_corner(self, goal, out);
		return;
	}
	lf_session_get_player_position(self->session, feet);
	space = lf_world_get_space_key(world);

	if (!self->path.valid || g_strcmp0(self->path.space, space) != 0 ||
	    flat_distance(self->path.start, feet) > PATH_CACHE_SLACK ||
	    fabsf(self->path.start[1] - feet[1]) > PATH_CACHE_SLACK * 2.0f ||
	    flat_distance(self->path.goal, goal) > PATH_GOAL_SLACK) {
		g_autoptr(GError) error = NULL;
		DoorQuery doors;

		doors.scene = lf_world_get_scene(world);
		doors.actions = lf_session_get_action_system(self->session);
		path_clear(&self->path);
		self->path.valid = TRUE;
		self->path.space = g_strdup(space);
		memcpy(self->path.start, feet, sizeof(feet));
		memcpy(self->path.goal, goal, sizeof(gfloat) * 3);
		grid = lf_navigator_ensure_for_world(world, &error);
		if (grid != NULL)
			self->path.points = lf_navigator_find_path(grid, feet, goal, 0, door_links,
			                                           &doors, NULL,
			                                           &self->path.n_floats, NULL);
		/* a goal off the grid (a door set in a wall): the path leads to
		 * the floor beside it, the goal itself is the last corner */
		if (grid != NULL && self->path.points == NULL) {
			gfloat near[3];

			if (lf_navigator_project_near(grid, goal, feet, PATH_NEAR_RADIUS, near))
				self->path.points = lf_navigator_find_path(grid, feet, near, 0, door_links,
				                                           &doors, NULL,
				                                           &self->path.n_floats, NULL);
			if (self->path.points != NULL) {
				self->path.points = g_renew(gfloat, self->path.points, self->path.n_floats + 3);
				memcpy(&self->path.points[self->path.n_floats], goal, sizeof(gfloat) * 3);
				self->path.n_floats += 3;
			}
		}
	}
	/* the first corner not reached yet (the goal's own sample last) */
	for (i = 0; self->path.points != NULL && i + 2 < self->path.n_floats; i += 3) {
		if (flat_distance(&self->path.points[i], feet) > PATH_CORNER_REACHED ||
		    i + 3 >= self->path.n_floats) {
			memcpy(out, &self->path.points[i], sizeof(gfloat) * 3);
			return;
		}
	}
}

/* fills the step, position and distance of a waypoint */
static void
set_step(
	LfQuestGuidance     *self,
	LfQuestWaypoint     *w,
	LfQuestWaypointStep  step,
	const gfloat        *position,
	const gchar         *label
){
	w->step = step;
	g_free(w->label);
	w->label = g_strdup(label);
	if (position != NULL && self->session != NULL) {
		gfloat feet[3];

		w->has_position = TRUE;
		memcpy(w->position, position, sizeof(w->position));
		lf_session_get_player_position(self->session, feet);
		w->distance = sqrtf((position[0] - feet[0]) * (position[0] - feet[0]) +
		                    (position[1] - feet[1]) * (position[1] - feet[1]) +
		                    (position[2] - feet[2]) * (position[2] - feet[2]));
	} else {
		w->has_position = FALSE;
		w->distance = -1.0f;
	}
}

/* the location's name for labels */
static const gchar *
town_label(const LfQuestBinding *site)
{
	if (site->location_name != NULL && site->location_name[0] != '\0')
		return site->location_name;
	return site->name != NULL ? site->name : "?";
}

/*
 * resolve:
 * The step towards @o's site in the session's world as @tier allows
 * (see lf_quest_guidance_get_waypoint()).
 */
static void
resolve(
	LfQuestGuidance        *self,
	const LfQuestObjective *o,
	LfQuestGuidanceTier     tier,
	LfQuestWaypoint        *w
){
	const LfQuestBinding *site;
	LfQuestSessionWorld *qworld;
	LfWorld *world;
	LfSpace space;
	gboolean at_site;
	gfloat point[3];

	site = &o->site;
	world = lf_session_get_world(self->session);
	qworld = lf_session_get_quest_world(self->session);
	space = lf_world_get_space(world);
	at_site = qworld != NULL && lf_quest_world_is_player_at(LF_QUEST_WORLD(qworld), site);

	/* --- another location: out of here, then there --- */
	if (!same_pixel(world, site)) {
		if (space != LF_SPACE_EXTERIOR) {
			if (exit_door(self, point)) {
				gfloat corner[3];

				path_corner(self, point, corner);
				set_step(self, w, LF_QUEST_WAYPOINT_STEP_EXIT, corner, "Exit");
			} else {
				set_step(self, w, LF_QUEST_WAYPOINT_STEP_EXIT, NULL, "Exit");
			}
			return;
		}
		{
			gint left;
			gboolean road;

			/* along the road network, a pixel at a time */
			set_step(self, w, LF_QUEST_WAYPOINT_STEP_TRAVEL,
			         travel_point(self, site, point, &left, &road) ? point : NULL, town_label(site));
			w->route_left = left;
			w->on_road = road;
		}
		return;
	}

	/* --- the right location, the town tier: no further --- */
	if (tier == LF_QUEST_GUIDANCE_TIER_TOWN) {
		set_step(self, w, LF_QUEST_WAYPOINT_STEP_AREA, NULL, town_label(site));
		return;
	}

	/* --- at the site: the target in this space, or simply here --- */
	if (at_site) {
		if (target_point(self, o, point)) {
			gfloat corner[3];

			w->has_target = TRUE;
			memcpy(w->target, point, sizeof(point));
			path_corner(self, point, corner);
			set_step(self, w, LF_QUEST_WAYPOINT_STEP_TARGET, corner,
			         o->target_name != NULL ? o->target_name : "?");
		} else {
			set_step(self, w, LF_QUEST_WAYPOINT_STEP_HERE, NULL,
			         site->name != NULL ? site->name : town_label(site));
		}
		return;
	}

	/* --- the right town, elsewhere: out, then in by the site's door --- */
	if (space != LF_SPACE_EXTERIOR) {
		if (exit_door(self, point)) {
			gfloat corner[3];

			path_corner(self, point, corner);
			set_step(self, w, LF_QUEST_WAYPOINT_STEP_EXIT, corner, "Exit");
		} else {
			set_step(self, w, LF_QUEST_WAYPOINT_STEP_EXIT, NULL, "Exit");
		}
		return;
	}
	switch (site->site_kind) {
	case LF_QUEST_SITE_BUILDING:
		/* the planned path to the door: its next corner */
		if (building_door(self, site, point)) {
			gfloat corner[3];

			path_corner(self, point, corner);
			set_step(self, w, LF_QUEST_WAYPOINT_STEP_ENTER, corner,
			         site->name != NULL ? site->name : town_label(site));
			w->has_target = TRUE;
			memcpy(w->target, point, sizeof(point));
		} else {
			set_step(self, w, LF_QUEST_WAYPOINT_STEP_ENTER, NULL,
			         site->name != NULL ? site->name : town_label(site));
		}
		return;
	case LF_QUEST_SITE_DUNGEON:
		if (dungeon_entrance(self, site, point)) {
			gfloat corner[3];

			path_corner(self, point, corner);
			set_step(self, w, LF_QUEST_WAYPOINT_STEP_ENTER, corner,
			         site->name != NULL ? site->name : town_label(site));
			w->has_target = TRUE;
			memcpy(w->target, point, sizeof(point));
		} else {
			set_step(self, w, LF_QUEST_WAYPOINT_STEP_ENTER, NULL,
			         site->name != NULL ? site->name : town_label(site));
		}
		return;
	case LF_QUEST_SITE_EXTERIOR:
	default:
		/* an outdoor site the player stands in: what is placed, else the spot */
		if (target_point(self, o, point)) {
			gfloat corner[3];

			w->has_target = TRUE;
			memcpy(w->target, point, sizeof(point));
			path_corner(self, point, corner);
			set_step(self, w, LF_QUEST_WAYPOINT_STEP_TARGET, corner,
			         o->target_name != NULL ? o->target_name : "?");
		} else {
			set_step(self, w, LF_QUEST_WAYPOINT_STEP_HERE,
			         location_point(self, site, point) ? point : NULL, town_label(site));
		}
		return;
	}
}

/*
 * nearest_sited:
 * The waypoint follows the sited objective nearest to the player on the
 * world map (a quest whose conditions are alternatives, as S0000999's
 * royal families, leads to the closest one); the first of equals, the
 * first sited without a map pixel.
 */
static const LfQuestObjective *
nearest_sited(
	LfQuestGuidance *self,
	GPtrArray       *objectives
){
	const LfQuestObjective *best;
	gint64 best_distance;
	gint x;
	gint y;
	guint i;

	best = first_sited(objectives);
	if (best == NULL || self->session == NULL || lf_session_get_world(self->session) == NULL ||
	    !lf_world_get_map_pixel(lf_session_get_world(self->session), &x, &y))
		return best;
	best_distance = G_MAXINT64;
	for (i = 0; i < objectives->len; i++) {
		const LfQuestObjective *o;
		gint64 distance;

		o = (const LfQuestObjective *)g_ptr_array_index(objectives, i);
		if (o->site.site_kind == LF_QUEST_SITE_NONE || o->site.map_x < 0 || o->site.map_y < 0)
			continue;
		distance = (gint64)(o->site.map_x - x) * (o->site.map_x - x) +
		           (gint64)(o->site.map_y - y) * (o->site.map_y - y);
		if (distance < best_distance) {
			best = o;
			best_distance = distance;
		}
	}
	return best;
}

/* M24: the objective chosen for @uid (lf_quest_guidance_set_objective()),
 * when it is still an objective of the run and has a site */
static const LfQuestObjective *
chosen_sited(
	LfQuestGuidance *self,
	guint64          uid,
	GPtrArray       *objectives
){
	const gchar *text;
	gint64 key;
	guint i;

	key = (gint64)uid;
	text = g_hash_table_lookup(self->chosen, &key);
	if (text == NULL)
		return NULL;
	for (i = 0; i < objectives->len; i++) {
		const LfQuestObjective *o = (const LfQuestObjective *)g_ptr_array_index(objectives, i);

		if (o->site.site_kind != LF_QUEST_SITE_NONE && g_strcmp0(o->text, text) == 0)
			return o;
	}
	return NULL;
}

void
lf_quest_guidance_set_objective(
	LfQuestGuidance *self,
	guint64          uid,
	const gchar     *text
){
	gint64 *key;

	g_return_if_fail(LF_IS_QUEST_GUIDANCE(self));

	key = g_new(gint64, 1);
	*key = (gint64)uid;
	if (text == NULL || *text == '\0') {
		g_hash_table_remove(self->chosen, key);
		g_free(key);
		return;
	}
	g_hash_table_replace(self->chosen, key, g_strdup(text));
}

const gchar *
lf_quest_guidance_get_objective(
	LfQuestGuidance *self,
	guint64          uid
){
	gint64 key;

	g_return_val_if_fail(LF_IS_QUEST_GUIDANCE(self), NULL);

	key = (gint64)uid;
	return g_hash_table_lookup(self->chosen, &key);
}

guint64
lf_quest_guidance_get_focus(LfQuestGuidance *self)
{
	g_autofree guint64 *tracked = NULL;
	guint n;
	guint i;

	g_return_val_if_fail(LF_IS_QUEST_GUIDANCE(self), 0);

	tracked = lf_quest_guidance_get_tracked(self, &n);
	for (i = 0; i < n; i++) {
		g_autoptr(GPtrArray) objectives = NULL;

		if (!run_active(self, tracked[i]) || abandoned_index(self, tracked[i]) >= 0)
			continue;
		objectives = lf_quest_guidance_get_objectives(self, tracked[i]);
		if (first_sited(objectives) != NULL)
			return tracked[i];
	}
	return 0;
}

LfQuestWaypoint *
lf_quest_guidance_get_waypoint(
	LfQuestGuidance *self,
	guint64          uid
){
	g_autoptr(GPtrArray) objectives = NULL;
	const LfQuestObjective *o;
	LfQuestWaypoint *w;
	LfQuestGuidanceTier tier;

	g_return_val_if_fail(LF_IS_QUEST_GUIDANCE(self), NULL);

	if (uid == 0)
		uid = lf_quest_guidance_get_focus(self);
	if (uid == 0 || (self->machine == NULL && !source_range(uid)) || !run_active(self, uid))
		return NULL;
	objectives = lf_quest_guidance_get_objectives(self, uid);
	if (objectives->len == 0)
		return NULL;
	o = chosen_sited(self, uid, objectives);
	if (o == NULL)
		o = nearest_sited(self, objectives);
	if (o == NULL)
		o = (const LfQuestObjective *)g_ptr_array_index(objectives, 0);

	w = waypoint_new(uid);
	w->objective = g_strdup(o->text);
	w->kind = o->kind;
	if (o->site.site_kind != LF_QUEST_SITE_NONE) {
		w->map_x = o->site.map_x;
		w->map_y = o->site.map_y;
	}
	tier = lf_quest_guidance_get_tier(self);
	/* journal tier, an abandoned quest, no site: nothing to point at */
	if (tier == LF_QUEST_GUIDANCE_TIER_JOURNAL || abandoned_index(self, uid) >= 0 ||
	    o->site.site_kind == LF_QUEST_SITE_NONE || self->session == NULL ||
	    lf_session_get_world(self->session) == NULL) {
		set_step(self, w, LF_QUEST_WAYPOINT_STEP_NONE, NULL,
		         o->site.site_kind != LF_QUEST_SITE_NONE ? town_label(&o->site) : NULL);
		return w;
	}
	resolve(self, o, tier, w);
	return w;
}

GPtrArray *
lf_quest_guidance_get_map_marks(LfQuestGuidance *self)
{
	g_autofree guint64 *tracked = NULL;
	GPtrArray *marks;
	guint n;
	guint i;

	g_return_val_if_fail(LF_IS_QUEST_GUIDANCE(self), NULL);

	marks = g_ptr_array_new_with_free_func((GDestroyNotify)lf_quest_objective_free);
	if (lf_quest_guidance_get_tier(self) == LF_QUEST_GUIDANCE_TIER_JOURNAL)
		return marks;
	/* the sources' own marks (a board's offers), tracked or not */
	for (i = 0; i < self->sources->len; i++) {
		g_autoptr(GPtrArray) more = NULL;
		guint j;

		more = lf_quest_objective_source_get_map_marks(
			(LfQuestObjectiveSource *)g_ptr_array_index(self->sources, i));
		for (j = 0; j < more->len; j++) {
			const LfQuestObjective *o;

			o = (const LfQuestObjective *)g_ptr_array_index(more, j);
			if (o->site.site_kind != LF_QUEST_SITE_NONE && o->site.map_x >= 0 &&
			    !lf_quest_guidance_is_tracked(self, o->uid))
				g_ptr_array_add(marks, lf_quest_objective_copy(o));
		}
	}
	tracked = lf_quest_guidance_get_tracked(self, &n);
	for (i = 0; i < n; i++) {
		g_autoptr(GPtrArray) objectives = NULL;
		guint j;

		if (!run_active(self, tracked[i]))
			continue;
		objectives = lf_quest_guidance_get_objectives(self, tracked[i]);
		for (j = 0; j < objectives->len; j++) {
			const LfQuestObjective *o;

			o = (const LfQuestObjective *)g_ptr_array_index(objectives, j);
			if (o->site.site_kind != LF_QUEST_SITE_NONE && o->site.map_x >= 0)
				g_ptr_array_add(marks, lf_quest_objective_copy(o));
		}
	}
	return marks;
}

gfloat *
lf_quest_guidance_get_space_targets(
	LfQuestGuidance *self,
	guint           *n_floats
){
	g_autofree guint64 *tracked = NULL;
	GArray *points;
	guint n;
	guint i;

	g_return_val_if_fail(LF_IS_QUEST_GUIDANCE(self), NULL);
	g_return_val_if_fail(n_floats != NULL, NULL);

	points = g_array_new(FALSE, FALSE, sizeof(gfloat));
	if (lf_quest_guidance_get_tier(self) == LF_QUEST_GUIDANCE_TIER_EXACT && self->session != NULL) {
		tracked = lf_quest_guidance_get_tracked(self, &n);
		for (i = 0; i < n; i++) {
			g_autoptr(LfQuestWaypoint) w = NULL;

			w = lf_quest_guidance_get_waypoint(self, tracked[i]);
			if (w != NULL && w->has_target)
				g_array_append_vals(points, w->target, 3);
		}
	}
	*n_floats = points->len;
	return (gfloat *)(gpointer)g_array_free(points, FALSE);
}

/* the site of a run's resource as bound (places) or where it stands (persons) */
static gboolean
resource_site(
	LfQuestGuidance *self,
	guint64          uid,
	guint            resource,
	LfQuestBinding  *out
){
	LfQuestRun *run;

	run = self->machine != NULL ? lf_quest_machine_find_run(self->machine, uid) : NULL;
	if (run == NULL || resource >= lf_quest_get_resource_count(run->quest))
		return FALSE;
	switch (lf_quest_get_resource(run->quest, resource)->kind) {
	case LF_QUEST_RESOURCE_PLACE:
		return place_site(run, (gint)resource, out);
	case LF_QUEST_RESOURCE_PERSON:
		if (self->session != NULL && lf_session_get_quest_world(self->session) != NULL) {
			LfQswPerson *person;

			person = lf_qsw_find_person(lf_session_get_quest_world(self->session), uid, resource);
			if (person != NULL && person->site.site_kind != LF_QUEST_SITE_NONE) {
				lf_quest_binding_clear(out);
				binding_copy_into(out, &person->site);
				return TRUE;
			}
		}
		return placed_site(run, (gint)resource, out);
	default:
		return FALSE;
	}
}

static void
add_key(
	GArray *keys,
	gint    key
){
	guint i;

	for (i = 0; i < keys->len; i++) {
		if (g_array_index(keys, gint, i) == key)
			return;
	}
	g_array_append_val(keys, key);
}

GArray *
lf_quest_guidance_get_building_marks(
	LfQuestGuidance *self,
	gint             region,
	gint             location
){
	g_autoptr(GPtrArray) marks = NULL;
	GArray *keys;
	guint i;

	g_return_val_if_fail(LF_IS_QUEST_GUIDANCE(self), NULL);

	keys = g_array_new(FALSE, FALSE, sizeof(gint));
	/* asked: always */
	for (i = 0; i < self->asked->len; i++) {
		LfQuestBinding site;
		const Pair *p;

		p = &g_array_index(self->asked, Pair, i);
		lf_quest_binding_init(&site, NULL);
		if (run_active(self, p->uid) && resource_site(self, p->uid, p->resource, &site) &&
		    site.site_kind == LF_QUEST_SITE_BUILDING && site.region == region &&
		    site.location == location && site.building >= 0)
			add_key(keys, site.building);
		lf_quest_binding_clear(&site);
	}
	/* tracked objectives: at the exact tier */
	if (lf_quest_guidance_get_tier(self) != LF_QUEST_GUIDANCE_TIER_EXACT)
		return keys;
	marks = lf_quest_guidance_get_map_marks(self);
	for (i = 0; i < marks->len; i++) {
		const LfQuestObjective *o;

		o = (const LfQuestObjective *)g_ptr_array_index(marks, i);
		if (o->site.site_kind == LF_QUEST_SITE_BUILDING && o->site.region == region &&
		    o->site.location == location && o->site.building >= 0)
			add_key(keys, o->site.building);
	}
	return keys;
}

/* --- places asked about --- */

/* marks the building discovered when the directory is the site's town */
static void
discover_asked(
	LfQuestGuidance *self,
	guint64          uid,
	guint            resource
){
	LfBuildingDirectory *directory;
	LfLocation *town;
	LfQuestBinding site;

	if (self->session == NULL)
		return;
	directory = lf_session_get_buildings(self->session);
	town = directory != NULL ? lf_building_directory_get_location(directory) : NULL;
	if (town == NULL)
		return;
	lf_quest_binding_init(&site, NULL);
	if (resource_site(self, uid, resource, &site) && site.site_kind == LF_QUEST_SITE_BUILDING &&
	    site.region == (gint)lf_location_get_region_index(town) &&
	    site.location == (gint)lf_location_get_location_index(town) && site.building >= 0)
		lf_building_directory_mark_discovered(directory, site.building);
	lf_quest_binding_clear(&site);
}

gboolean
lf_quest_guidance_mark_asked(
	LfQuestGuidance *self,
	guint64          uid,
	guint            resource
){
	Pair p;

	g_return_val_if_fail(LF_IS_QUEST_GUIDANCE(self), FALSE);

	if (pair_index(self->asked, uid, resource, NULL))
		return FALSE;
	p.uid = uid;
	p.resource = resource;
	g_array_append_val(self->asked, p);
	discover_asked(self, uid, resource);
	emit_changed(self);
	return TRUE;
}

gboolean
lf_quest_guidance_is_asked(
	LfQuestGuidance *self,
	guint64          uid,
	guint            resource
){
	g_return_val_if_fail(LF_IS_QUEST_GUIDANCE(self), FALSE);
	return pair_index(self->asked, uid, resource, NULL);
}

/* --- upkeep --- */

void
lf_quest_guidance_update(LfQuestGuidance *self)
{
	g_autofree guint64 *tracked = NULL;
	g_autofree guint64 *uids = NULL;
	guint n_uids;
	guint n;
	guint i;

	g_return_if_fail(LF_IS_QUEST_GUIDANCE(self));

	if (self->machine == NULL)
		return;

	/* --- the tracker keeps to runs that still exist --- */
	tracked = lf_quest_guidance_get_tracked(self, &n);
	for (i = 0; i < n; i++) {
		if (!run_active(self, tracked[i]))
			lf_quest_guidance_set_tracked(self, tracked[i], FALSE);
	}

	/* --- the last day of a clock, once per clock --- */
	uids = lf_quest_machine_get_quest_uids(self->machine, &n_uids);
	for (i = 0; i < n_uids; i++) {
		g_autofree gchar *journal = NULL;
		g_autofree gchar *title = NULL;
		gint64 key;
		gint clock;
		gint left;
		Pair p;

		key = (gint64)uids[i];
		if (!g_hash_table_contains(self->in_log, &key) || abandoned_index(self, uids[i]) >= 0)
			continue;
		left = run_deadline(self, uids[i], &clock);
		if (left < 0 || left > LF_QUEST_GUIDANCE_LAST_DAY || clock < 0 ||
		    pair_index(self->heralded, uids[i], (guint)clock, NULL))
			continue;
		p.uid = uids[i];
		p.resource = (guint)clock;
		g_array_append_val(self->heralded, p);
		journal = latest_journal(self, uids[i]);
		title = quest_title(self, uids[i], journal);
		herald(self, uids[i], LF_QUEST_HERALD_LAST_DAY, title);
	}
}

guint
lf_quest_guidance_repair(LfQuestGuidance *self)
{
	g_autofree guint64 *uids = NULL;
	g_autofree guint64 *tracked = NULL;
	guint repaired;
	guint n_uids;
	guint n;
	guint i;

	g_return_val_if_fail(LF_IS_QUEST_GUIDANCE(self), 0);

	if (self->machine == NULL)
		return 0;
	repaired = 0;

	/* --- abandoned runs stay aside; ended ones are forgotten --- */
	for (i = self->abandoned->len; i > 0; i--) {
		guint64 uid;

		uid = g_array_index(self->abandoned, guint64, i - 1);
		if (!run_active(self, uid)) {
			g_array_remove_index(self->abandoned, i - 1);
			repaired++;
		} else if (!lf_quest_machine_is_suspended(self->machine, uid)) {
			lf_quest_machine_set_suspended(self->machine, uid, TRUE);
			repaired++;
		}
	}
	/* --- runs suspended without being abandoned resume --- */
	uids = lf_quest_machine_get_quest_uids(self->machine, &n_uids);
	for (i = 0; i < n_uids; i++) {
		if (lf_quest_machine_is_suspended(self->machine, uids[i]) && abandoned_index(self, uids[i]) < 0) {
			lf_quest_machine_set_suspended(self->machine, uids[i], FALSE);
			repaired++;
		}
		/* runs that reached the log without being noticed (a load) */
		note_in_log(self, uids[i], FALSE);
	}
	/* --- tracked runs that left the log --- */
	tracked = lf_quest_guidance_get_tracked(self, &n);
	for (i = 0; i < n; i++) {
		if (!run_active(self, tracked[i]) || !in_log(self, tracked[i])) {
			lf_quest_guidance_set_tracked(self, tracked[i], FALSE);
			repaired++;
		}
	}
	/* --- the world: foes, quest items, persons --- */
	if (self->session != NULL && lf_session_get_quest_world(self->session) != NULL)
		repaired += lf_qsw_repair(lf_session_get_quest_world(self->session));
	emit_changed(self);
	return repaired;
}

/* --- objective sources (M13, U13.2) --- */

static void
on_source_changed(
	LfQuestObjectiveSource *source,
	gpointer                user_data
){
	(void)source;
	emit_changed(LF_QUEST_GUIDANCE(user_data));
}

gboolean
lf_quest_guidance_add_source(
	LfQuestGuidance        *self,
	LfQuestObjectiveSource *source
){
	gulong id;

	g_return_val_if_fail(LF_IS_QUEST_GUIDANCE(self), FALSE);
	g_return_val_if_fail(LF_IS_QUEST_OBJECTIVE_SOURCE(source), FALSE);

	if (g_ptr_array_find(self->sources, source, NULL))
		return FALSE;
	g_ptr_array_add(self->sources, g_object_ref(source));
	id = g_signal_connect(source, "changed", G_CALLBACK(on_source_changed), self);
	g_array_append_val(self->source_ids, id);
	emit_changed(self);
	return TRUE;
}

gboolean
lf_quest_guidance_remove_source(
	LfQuestGuidance        *self,
	LfQuestObjectiveSource *source
){
	g_autofree guint64 *tracked = NULL;
	guint index;
	guint n;
	guint i;

	g_return_val_if_fail(LF_IS_QUEST_GUIDANCE(self), FALSE);
	g_return_val_if_fail(LF_IS_QUEST_OBJECTIVE_SOURCE(source), FALSE);

	if (!g_ptr_array_find(self->sources, source, &index))
		return FALSE;
	/* its tracked runs leave the tracker before it goes */
	tracked = lf_quest_guidance_get_tracked(self, &n);
	for (i = 0; i < n; i++) {
		if (lf_quest_objective_source_owns(source, tracked[i]))
			lf_quest_guidance_set_tracked(self, tracked[i], FALSE);
	}
	g_signal_handler_disconnect(source, g_array_index(self->source_ids, gulong, index));
	g_array_remove_index(self->source_ids, index);
	g_ptr_array_remove_index(self->sources, index);
	emit_changed(self);
	return TRUE;
}

guint
lf_quest_guidance_get_source_count(LfQuestGuidance *self)
{
	g_return_val_if_fail(LF_IS_QUEST_GUIDANCE(self), 0);
	return self->sources->len;
}

LfQuestObjectiveSource *
lf_quest_guidance_find_source(
	LfQuestGuidance *self,
	guint64          uid
){
	g_return_val_if_fail(LF_IS_QUEST_GUIDANCE(self), NULL);
	return source_for(self, uid);
}

void
lf_quest_guidance_reset(LfQuestGuidance *self)
{
	g_return_if_fail(LF_IS_QUEST_GUIDANCE(self));

	lrg_quest_tracker_clear(self->tracker);
	g_array_set_size(self->abandoned, 0);
	g_array_set_size(self->asked, 0);
	g_array_set_size(self->heralded, 0);
	g_hash_table_remove_all(self->reached);
	g_hash_table_remove_all(self->in_log);
	g_hash_table_remove_all(self->prompts);
	g_hash_table_remove_all(self->chosen);
	self->replay = FALSE;
	self->tier = -1;
	emit_changed(self);
}

/* --- persistence --- */

static GVariant *
pairs_to_variant(GArray *pairs)
{
	GVariantBuilder builder;
	guint i;

	g_variant_builder_init(&builder, G_VARIANT_TYPE("a(tu)"));
	for (i = 0; i < pairs->len; i++) {
		const Pair *p;

		p = &g_array_index(pairs, Pair, i);
		g_variant_builder_add(&builder, "(tu)", p->uid, p->resource);
	}
	return g_variant_builder_end(&builder);
}

static void
pairs_from_variant(
	GVariant *variant,
	GArray   *out
){
	GVariantIter iter;
	Pair p;

	g_array_set_size(out, 0);
	if (variant == NULL)
		return;
	g_variant_iter_init(&iter, variant);
	while (g_variant_iter_next(&iter, "(tu)", &p.uid, &p.resource)) {
		if (!pair_index(out, p.uid, p.resource, NULL))
			g_array_append_val(out, p);
	}
}

GVariant *
lf_quest_guidance_save_state(LfQuestGuidance *self)
{
	g_autofree guint64 *tracked = NULL;
	GVariantBuilder builder;
	GVariantBuilder list;
	guint n;
	guint i;

	g_return_val_if_fail(LF_IS_QUEST_GUIDANCE(self), NULL);

	g_variant_builder_init(&builder, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add(&builder, "{sv}", "version", g_variant_new_uint32(GUIDANCE_STATE_VERSION));
	tracked = lf_quest_guidance_get_tracked(self, &n);
	g_variant_builder_init(&list, G_VARIANT_TYPE("at"));
	for (i = 0; i < n; i++)
		g_variant_builder_add(&list, "t", tracked[i]);
	g_variant_builder_add(&builder, "{sv}", "tracked", g_variant_builder_end(&list));
	g_variant_builder_init(&list, G_VARIANT_TYPE("at"));
	for (i = 0; i < self->abandoned->len; i++)
		g_variant_builder_add(&list, "t", g_array_index(self->abandoned, guint64, i));
	g_variant_builder_add(&builder, "{sv}", "abandoned", g_variant_builder_end(&list));
	g_variant_builder_add(&builder, "{sv}", "asked", pairs_to_variant(self->asked));
	g_variant_builder_add(&builder, "{sv}", "heralded", pairs_to_variant(self->heralded));
	g_variant_builder_add(&builder, "{sv}", "tier", g_variant_new_int32(self->tier));

	/* the open questions' words (G7): a load asks them again with their text */
	if (self->machine != NULL) {
		g_autofree guint *pending = NULL;
		guint n_pending;
		guint k;

		g_variant_builder_init(&list, G_VARIANT_TYPE("a(utus)"));
		pending = lf_quest_machine_get_pending_prompts(self->machine, &n_pending);
		for (k = 0; k < n_pending; k++) {
			PromptText *p;

			p = (PromptText *)g_hash_table_lookup(self->prompts, GUINT_TO_POINTER(pending[k]));
			if (p != NULL)
				g_variant_builder_add(&list, "(utus)", pending[k], p->uid, p->message, p->text);
		}
		g_variant_builder_add(&builder, "{sv}", "prompt-text", g_variant_builder_end(&list));
	}
	{
		GHashTableIter iter;
		gpointer item;

		g_variant_builder_init(&list, G_VARIANT_TYPE("a(tu)"));
		g_hash_table_iter_init(&iter, self->reached);
		while (g_hash_table_iter_next(&iter, &item, NULL)) {
			guint64 uid;
			guint task;

			if (sscanf((const gchar *)item, "%" G_GUINT64_FORMAT ":%u", &uid, &task) == 2)
				g_variant_builder_add(&list, "(tu)", uid, task);
		}
		g_variant_builder_add(&builder, "{sv}", "reached", g_variant_builder_end(&list));
	}
	return g_variant_builder_end(&builder);
}

/* suspends the abandoned runs that exist (again: the machine does not save it) */
static void
apply_abandoned(LfQuestGuidance *self)
{
	guint i;

	for (i = 0; self->machine != NULL && i < self->abandoned->len; i++)
		lf_quest_machine_set_suspended(self->machine, g_array_index(self->abandoned, guint64, i), TRUE);
}

/* marks every run already in the log as announced (after a load) */
static void
note_existing(LfQuestGuidance *self)
{
	g_autofree guint64 *uids = NULL;
	guint n;
	guint i;

	g_hash_table_remove_all(self->in_log);
	if (self->machine == NULL)
		return;
	uids = lf_quest_machine_get_quest_uids(self->machine, &n);
	for (i = 0; i < n; i++) {
		if (abandoned_index(self, uids[i]) >= 0 || !in_log(self, uids[i]))
			continue;
		remember_in_log(self, uids[i]);
	}
}

gboolean
lf_quest_guidance_restore_state(
	LfQuestGuidance  *self,
	GVariant         *state,
	GError          **error
){
	g_autoptr(GVariant) tracked = NULL;
	g_autoptr(GVariant) abandoned = NULL;
	g_autoptr(GVariant) asked = NULL;
	g_autoptr(GVariant) heralded = NULL;
	g_autoptr(GVariant) reached = NULL;
	g_autoptr(GVariant) prompt_text = NULL;
	g_autoptr(GVariant) ids = NULL;
	GVariantBuilder strings;
	GVariantDict dict;
	GVariantIter iter;
	guint32 version;
	gint32 tier;
	guint64 uid;

	g_return_val_if_fail(LF_IS_QUEST_GUIDANCE(self), FALSE);
	g_return_val_if_fail(state != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	/* --- staged: everything is checked before anything changes --- */
	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "guidance: the state is not a{sv}");
		return FALSE;
	}
	g_variant_dict_init(&dict, state);
	if (!g_variant_dict_lookup(&dict, "version", "u", &version) || version != GUIDANCE_STATE_VERSION) {
		g_variant_dict_clear(&dict);
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "guidance: unknown state version");
		return FALSE;
	}
	tracked = g_variant_dict_lookup_value(&dict, "tracked", G_VARIANT_TYPE("at"));
	abandoned = g_variant_dict_lookup_value(&dict, "abandoned", G_VARIANT_TYPE("at"));
	asked = g_variant_dict_lookup_value(&dict, "asked", G_VARIANT_TYPE("a(tu)"));
	heralded = g_variant_dict_lookup_value(&dict, "heralded", G_VARIANT_TYPE("a(tu)"));
	reached = g_variant_dict_lookup_value(&dict, "reached", G_VARIANT_TYPE("a(tu)"));
	/* optional: saves from before the questions kept their words have none */
	prompt_text = g_variant_dict_lookup_value(&dict, "prompt-text", G_VARIANT_TYPE("a(utus)"));
	tier = -1;
	if (g_variant_dict_contains(&dict, "tier") && !g_variant_dict_lookup(&dict, "tier", "i", &tier))
		tier = -2;
	g_variant_dict_clear(&dict);
	if (tracked == NULL || abandoned == NULL || asked == NULL || heralded == NULL || reached == NULL ||
	    tier < -1 || tier > (gint32)LF_QUEST_GUIDANCE_TIER_EXACT) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "guidance: a field is missing, mistyped or out of range");
		return FALSE;
	}

	/* --- apply --- */
	g_variant_builder_init(&strings, G_VARIANT_TYPE_STRING_ARRAY);
	g_variant_iter_init(&iter, tracked);
	while (g_variant_iter_next(&iter, "t", &uid)) {
		g_autofree gchar *id = uid_id(uid);

		g_variant_builder_add(&strings, "s", id);
	}
	ids = g_variant_ref_sink(g_variant_builder_end(&strings));
	if (!lrg_quest_tracker_from_variant(self->tracker, ids, error))
		return FALSE;
	g_array_set_size(self->abandoned, 0);
	g_variant_iter_init(&iter, abandoned);
	while (g_variant_iter_next(&iter, "t", &uid)) {
		if (abandoned_index(self, uid) < 0)
			g_array_append_val(self->abandoned, uid);
	}
	pairs_from_variant(asked, self->asked);
	pairs_from_variant(heralded, self->heralded);
	g_hash_table_remove_all(self->reached);
	g_variant_iter_init(&iter, reached);
	{
		guint32 task;

		while (g_variant_iter_next(&iter, "(tu)", &uid, &task))
			g_hash_table_add(self->reached, g_strdup_printf("%" G_GUINT64_FORMAT ":%u", uid, task));
	}
	self->tier = tier;
	g_hash_table_remove_all(self->prompts);
	self->replay = FALSE;
	if (prompt_text != NULL) {
		guint32 prompt_id;
		guint32 message;
		const gchar *text;
		guint64 prompt_uid;

		g_variant_iter_init(&iter, prompt_text);
		while (g_variant_iter_next(&iter, "(utu&s)", &prompt_id, &prompt_uid, &message, &text)) {
			PromptText *p;

			p = g_new0(PromptText, 1);
			p->uid = prompt_uid;
			p->message = message;
			p->text = g_strdup(text);
			g_hash_table_insert(self->prompts, GUINT_TO_POINTER(prompt_id), p);
			self->replay = TRUE;
		}
	}
	apply_abandoned(self);
	note_existing(self);
	emit_changed(self);
	return TRUE;
}

/* ------------------------------------------------------------------ */
/* attached to a session                                                */
/* ------------------------------------------------------------------ */

static GVariant *
section_save(
	gpointer   user_data,
	GError   **error
){
	(void)error;
	return lf_quest_guidance_save_state(LF_QUEST_GUIDANCE(user_data));
}

static gboolean
section_load(
	GVariant  *state,
	gpointer   user_data,
	GError   **error
){
	g_autoptr(GError) local = NULL;

	(void)error;
	/* a broken section costs the guidance, never the character */
	if (!lf_quest_guidance_restore_state(LF_QUEST_GUIDANCE(user_data), state, &local))
		g_message("guidance: save section skipped: %s", local->message);
	return TRUE;
}

static gboolean
on_new_game(
	LfHookEvent *event,
	gpointer     user_data
){
	(void)event;
	lf_quest_guidance_reset(LF_QUEST_GUIDANCE(user_data));
	return FALSE;
}

/* after every section: the abandoned runs suspended again, the log noted */
static gboolean
on_load(
	LfHookEvent *event,
	gpointer     user_data
){
	LfQuestGuidance *self;

	(void)event;
	self = LF_QUEST_GUIDANCE(user_data);
	apply_abandoned(self);
	note_existing(self);
	emit_changed(self);
	return FALSE;
}

/*
 * replay_prompts:
 * After a load the machine still waits for its open questions but the
 * boxes that showed them are gone.  Their words were saved with the
 * guidance; once the world runs again each is asked again through
 * %LF_HOOK_QUEST_PROMPT, as when the quest first raised it (the message
 * box, or a script's handler, answers it).
 */
static void
replay_prompts(LfQuestGuidance *self)
{
	g_autofree guint *pending = NULL;
	guint n_pending;
	guint i;

	self->replay = FALSE;
	if (self->machine == NULL || self->hooks == NULL)
		return;
	pending = lf_quest_machine_get_pending_prompts(self->machine, &n_pending);
	for (i = 0; i < n_pending; i++) {
		g_autoptr(LfHookEvent) event = NULL;
		PromptText *p;
		LfQuest *quest;

		p = (PromptText *)g_hash_table_lookup(self->prompts, GUINT_TO_POINTER(pending[i]));
		if (p == NULL)
			continue;
		quest = lf_quest_machine_get_quest(self->machine, p->uid);
		event = lf_hook_event_new(LF_HOOK_QUEST_PROMPT);
		lf_hook_event_set_int(event, "uid", (gint64)p->uid);
		lf_hook_event_set_string(event, "quest", quest != NULL ? lf_quest_get_name(quest) : "");
		lf_hook_event_set_int(event, "prompt", (gint64)pending[i]);
		lf_hook_event_set_int(event, "message", (gint64)p->message);
		lf_hook_event_set_string(event, "text", p->text);
		lf_hook_bus_emit(self->hooks, event);
	}
}

static gboolean
on_post_update(
	LfHookEvent *event,
	gpointer     user_data
){
	LfQuestGuidance *self;

	(void)event;
	self = LF_QUEST_GUIDANCE(user_data);
	lf_quest_guidance_update(self);
	if (self->replay)
		replay_prompts(self);
	return FALSE;
}

/* a question the quests raised: its words are kept for the next save */
static gboolean
on_quest_prompt(
	LfHookEvent *event,
	gpointer     user_data
){
	LfQuestGuidance *self;
	PromptText *p;
	const gchar *text;
	guint id;

	self = LF_QUEST_GUIDANCE(user_data);
	id = (guint)lf_hook_event_get_int(event, "prompt", 0);
	text = lf_hook_event_get_string(event, "text");
	if (text == NULL)
		return FALSE;
	p = g_new0(PromptText, 1);
	p->uid = (guint64)lf_hook_event_get_int(event, "uid", 0);
	p->message = (guint)lf_hook_event_get_int(event, "message", 0);
	p->text = g_strdup(text);
	g_hash_table_insert(self->prompts, GUINT_TO_POINTER(id), p);
	return FALSE;
}

/*
 * on_topic_asked:
 * "Where is ...?" about a quest's place or person: the building is
 * marked from now on (the transform hook's subject is left alone).
 */
static gboolean
on_topic_asked(
	LfHookEvent *event,
	gpointer     user_data
){
	LfQuestGuidance *self;
	LfQuest *quest;
	const gchar *caption;
	guint64 uid;
	guint i;

	self = LF_QUEST_GUIDANCE(user_data);
	uid = (guint64)lf_hook_event_get_int(event, "quest-uid", 0);
	caption = lf_hook_event_get_string(event, "caption");
	quest = uid != 0 && self->machine != NULL ? lf_quest_machine_get_quest(self->machine, uid) : NULL;
	if (quest == NULL || caption == NULL)
		return FALSE;
	for (i = 0; i < lf_quest_get_resource_count(quest); i++) {
		const LfQuestResource *r;
		const LfQuestBinding *b;

		r = lf_quest_get_resource(quest, i);
		if (r->kind != LF_QUEST_RESOURCE_PLACE && r->kind != LF_QUEST_RESOURCE_PERSON)
			continue;
		b = lf_quest_machine_get_binding(self->machine, uid, r->name);
		if ((b != NULL && g_strcmp0(b->name, caption) == 0) || g_strcmp0(r->name, caption) == 0)
			lf_quest_guidance_mark_asked(self, uid, i);
	}
	return FALSE;
}

/* a town entered: its asked quest buildings are discovered there */
static gboolean
on_location_enter(
	LfHookEvent *event,
	gpointer     user_data
){
	LfQuestGuidance *self;
	guint i;

	(void)event;
	self = LF_QUEST_GUIDANCE(user_data);
	for (i = 0; i < self->asked->len; i++)
		discover_asked(self, g_array_index(self->asked, Pair, i).uid,
		               g_array_index(self->asked, Pair, i).resource);
	return FALSE;
}

static void
connect_hook(
	LfQuestGuidance *self,
	LfHookPoint      point,
	LfHookFunc       func,
	gint             priority
){
	guint id;

	id = lf_hook_bus_connect_full(self->hooks, point, GUIDANCE_HOOK_OWNER, func, self, NULL, priority);
	g_array_append_val(self->hook_ids, id);
}

LfQuestGuidance *
lf_quest_guidance_attach(LfSession *session)
{
	LfQuestGuidance *self;
	LfSaveGame *save;

	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	self = lf_quest_guidance_get_for_session(session);
	if (self != NULL)
		return self;
	if (lf_session_get_quest_machine(session) == NULL)
		return NULL;
	self = lf_quest_guidance_new(lf_session_get_quest_machine(session), lf_session_get_config(session));
	self->session = session;
	g_object_add_weak_pointer(G_OBJECT(session), (gpointer *)&self->session);
	g_object_set_data_full(G_OBJECT(session), GUIDANCE_DATA_KEY, self, g_object_unref);
	if (lf_session_get_hooks(session) != NULL) {
		self->hooks = (LfHookBus *)g_object_ref(lf_session_get_hooks(session));
		/* before the session starts the new game's quests (-90) */
		connect_hook(self, LF_HOOK_NEW_GAME, on_new_game, -95);
		connect_hook(self, LF_HOOK_LOAD, on_load, LF_HOOK_PRIORITY_LATE);
		connect_hook(self, LF_HOOK_POST_UPDATE, on_post_update, 0);
		/* early (before the message box consumes it), never consuming: the words of every question, for the save */
		connect_hook(self, LF_HOOK_QUEST_PROMPT, on_quest_prompt, LF_HOOK_PRIORITY_EARLY);
		connect_hook(self, LF_HOOK_TOPIC_ASKED, on_topic_asked, LF_HOOK_PRIORITY_LATE);
		/* after the session pointed the building directory at the town */
		connect_hook(self, LF_HOOK_LOCATION_ENTER, on_location_enter, LF_HOOK_PRIORITY_LATE);
	}
	save = lf_session_get_save_game(session);
	if (save != NULL)
		lf_save_game_register_section(save, LF_QUEST_GUIDANCE_SAVE_SECTION, LF_SAVE_VERSION_GUIDANCE,
		                              section_save, section_load, g_object_ref(self), g_object_unref);
	return self;
}

LfQuestGuidance *
lf_quest_guidance_get_for_session(LfSession *session)
{
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);
	return (LfQuestGuidance *)g_object_get_data(G_OBJECT(session), GUIDANCE_DATA_KEY);
}
