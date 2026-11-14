/*
 * lf-brain-decide.c - the brain's goals and its table of priorities
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M24.  lf_brain_decide() is the brain's whole judgment in code: a table
 * read from the top, the first row whose condition holds decides.  The
 * rows every goal shares come first (a character to create, death, the
 * prompt on the screen, foes, loot, wounds, letters to read), then the
 * goal's own stages (getting to the town, joining, asking for work, the
 * crimes of an initiation), and last the quest stage: the objective of
 * the goal's quest run, played through the quest log's waypoint.  It
 * reads facts, the model's judgments and the brain's memory only, and
 * changes nothing (docs/brain/brain.org "The table").
 */

#include "brain/lf-brain-private.h"

#include <string.h>

/* =========================================================================
 * Small owned structs
 * ========================================================================= */

void
lf_brain_action_clear(LfBrainAction *action)
{
	g_clear_pointer(&action->target, g_free);
	g_clear_pointer(&action->extra, g_free);
	g_clear_pointer(&action->why, g_free);
	action->kind = LF_BRAIN_ACTION_NONE;
	action->number = 0;
}

void
lf_brain_judgments_clear(LfBrainJudgments *judgments)
{
	g_clear_pointer(&judgments->offer, g_free);
	g_clear_pointer(&judgments->crime, g_free);
	g_clear_pointer(&judgments->chargen_class, g_free);
	/* the picks are kept as a table: emptied, made on the first clear */
	if (judgments->picks == NULL)
		judgments->picks = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
	else
		g_hash_table_remove_all(judgments->picks);
	g_clear_pointer(&judgments->spell_foe, g_free);
	g_clear_pointer(&judgments->spell, g_free);
	g_clear_pointer(&judgments->answer_for, g_free);
	g_clear_pointer(&judgments->answer, g_free);
	/* the refused answers: a list kept as the picks are */
	if (judgments->wrong == NULL)
		judgments->wrong = g_ptr_array_new_with_free_func(g_free);
	else
		g_ptr_array_set_size(judgments->wrong, 0);
	judgments->prompt_yes = -1.0;
	judgments->prompt_id = 0;
	judgments->flee = -1.0;
	judgments->objective = -1;
	judgments->accept_offer = -1.0;
}

void
lf_brain_memory_init(LfBrainMemory *memory)
{
	memset(memory, 0, sizeof *memory);
	memory->tries = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	memory->read = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	memory->asked = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	memory->avoid = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	memory->avoid_names = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
	memory->bare_tries = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	memory->untouchable = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
	memory->blocked_fought = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	memory->signatures = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
	memory->last_failed = g_strdup("");
	memory->trained_at = -1;
	memory->work_reputation = G_MININT;
	memory->sold_day = -1;
	memory->work_failed_day = -1;
	memory->cure_day = -1;
	memory->cure_refused_day = -1;
	memory->need_metal = 0;
	memory->weapon_day = -1;
}

void
lf_brain_memory_clear(LfBrainMemory *memory)
{
	g_clear_pointer(&memory->tries, g_hash_table_unref);
	g_clear_pointer(&memory->read, g_hash_table_unref);
	g_clear_pointer(&memory->asked, g_hash_table_unref);
	g_clear_pointer(&memory->avoid, g_hash_table_unref);
	g_clear_pointer(&memory->avoid_names, g_hash_table_unref);
	g_clear_pointer(&memory->bare_tries, g_hash_table_unref);
	g_clear_pointer(&memory->untouchable, g_hash_table_unref);
	g_clear_pointer(&memory->blocked_fought, g_hash_table_unref);
	g_clear_pointer(&memory->signatures, g_hash_table_unref);
	g_clear_pointer(&memory->last_failed, g_free);
	g_clear_pointer(&memory->questor, g_free);
	g_clear_pointer(&memory->anchor_location, g_free);
}

guint
lf_brain_memory_tries(
	const LfBrainMemory *memory,
	guint64              uid,
	const gchar         *task,
	LfQuestObjectiveKind kind
){
	g_autofree gchar *key = NULL;

	if (memory == NULL || memory->tries == NULL)
		return 0;
	key = g_strdup_printf("%" G_GUINT64_FORMAT ":%s:%d", uid, task != NULL ? task : "", (gint)kind);
	return GPOINTER_TO_UINT(g_hash_table_lookup(memory->tries, key));
}

static const gchar *const action_nicks[] = {
	"none", "chargen", "reload", "answer", "fight", "cast", "bare", "equip", "flee", "rest", "loot", "read", "leave",
	"travel", "wait", "enter", "join", "ask-work", "follow", "meet", "take", "defeat", "drop",
	"crime", "focus", "summon", "unlock", "reply", "surrender", "court", "train", "donate", "sell", "borrow", "buy-spell", "cure", "buy-weapon", "human-form", "recall", "choose", "deposit", "use", "done", "fail"
};

const gchar *
lf_brain_action_kind_nick(LfBrainActionKind kind)
{
	if ((guint)kind >= G_N_ELEMENTS(action_nicks))
		return "?";
	return action_nicks[kind];
}

/* =========================================================================
 * Goals
 * ========================================================================= */

void
lf_brain_goal_clear(LfBrainGoal *goal)
{
	g_clear_pointer(&goal->text, g_free);
	g_clear_pointer(&goal->name, g_free);
	g_clear_pointer(&goal->town, g_free);
	g_clear_pointer(&goal->region, g_free);
	goal->kind = LF_BRAIN_GOAL_PLAY;
}

/*
 * lf_brain_goal_parse:
 * "KIND[:NAME][@TOWN[,REGION]]".  The kinds: play, opening, guild,
 * daedra, mainquest, ending.  A guild needs its name.
 */
gboolean
lf_brain_goal_parse(
	const gchar  *text,
	LfBrainGoal  *goal,
	GError      **error
){
	static const gchar *const kinds[] = { "play", "opening", "guild", "daedra", "mainquest", "ending", NULL };
	g_autofree gchar *copy = NULL;
	gchar *at;
	gchar *colon;
	guint i;

	memset(goal, 0, sizeof *goal);
	if (text == NULL || *text == '\0')
		text = "play";
	copy = g_strstrip(g_strdup(text));
	/* a quoted goal (a setting given as "guild:...") loses its quotes */
	if (strlen(copy) >= 2 && (copy[0] == '"' || copy[0] == '\'') && copy[strlen(copy) - 1] == copy[0]) {
		memmove(copy, copy + 1, strlen(copy));
		copy[strlen(copy) - 1] = '\0';
		g_strstrip(copy);
	}
	goal->text = g_strdup(copy);

	/* @TOWN[,REGION] */
	at = strchr(copy, '@');
	if (at != NULL) {
		gchar *comma;

		*at++ = '\0';
		comma = strchr(at, ',');
		if (comma != NULL) {
			*comma++ = '\0';
			goal->region = g_strstrip(g_strdup(comma));
		}
		goal->town = g_strstrip(g_strdup(at));
	}
	/* KIND[:NAME] */
	colon = strchr(copy, ':');
	if (colon != NULL) {
		*colon++ = '\0';
		goal->name = g_strstrip(g_strdup(colon));
		if (*goal->name == '\0')
			g_clear_pointer(&goal->name, g_free);
	}
	g_strstrip(copy);
	for (i = 0; kinds[i] != NULL; i++)
		if (g_ascii_strcasecmp(copy, kinds[i]) == 0)
			break;
	if (kinds[i] == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "brain: unknown goal '%s' (play, opening, guild:NAME, daedra:NAME, mainquest, ending:NAME)",
		            text);
		lf_brain_goal_clear(goal);
		return FALSE;
	}
	goal->kind = (LfBrainGoalKind)i;
	if ((goal->kind == LF_BRAIN_GOAL_GUILD || goal->kind == LF_BRAIN_GOAL_ENDING ||
	     goal->kind == LF_BRAIN_GOAL_DAEDRA) && goal->name == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "brain: the goal '%s' needs a name (%s:NAME)",
		            text, kinds[i]);
		lf_brain_goal_clear(goal);
		return FALSE;
	}
	return TRUE;
}

const gchar *
lf_brain_goal_town(const LfBrainGoal *goal)
{
	if (goal->town != NULL)
		return goal->town;
	/* every guild the certification plays has its hall in the city */
	return "Daggerfall";
}

const gchar *
lf_brain_goal_region(const LfBrainGoal *goal)
{
	if (goal->region != NULL)
		return goal->region;
	return lf_brain_goal_town(goal);
}

gboolean
lf_brain_goal_by_initiation(const LfBrainGoal *goal)
{
	if (goal->kind != LF_BRAIN_GOAL_GUILD || goal->name == NULL)
		return FALSE;
	return g_strrstr(goal->name, "Thieves") != NULL || g_strrstr(goal->name, "Brotherhood") != NULL;
}

/* =========================================================================
 * The objective to play next
 * ========================================================================= */

/* the quest's work before the return to who gave it */
static gint
objective_rank(
	const LfBrainObjective *objective,
	const gchar            *questor
){
	switch (objective->kind) {
	case LF_QUEST_OBJECTIVE_DEFEAT:
	case LF_QUEST_OBJECTIVE_WOUND:
	case LF_QUEST_OBJECTIVE_FIND_FOE:
	case LF_QUEST_OBJECTIVE_CLEAR_LEVEL:
		return 0;
	case LF_QUEST_OBJECTIVE_FIND_ITEM:
	case LF_QUEST_OBJECTIVE_GET_ITEM:
		return 1;
	case LF_QUEST_OBJECTIVE_GO_TO:
		return 2;
	case LF_QUEST_OBJECTIVE_TALK_TO:
		return questor != NULL && *questor != '\0' && g_strcmp0(objective->target, questor) == 0 ? 6 : 3;
	case LF_QUEST_OBJECTIVE_LEAVE_ITEM:
		return 4;
	case LF_QUEST_OBJECTIVE_DELIVER:
	default:
		return 5;
	}
}

/* an objective with a site that is not a delivery waiting for its item */
static gboolean
has_actionable(const LfBrainQuest *quest)
{
	guint i;

	for (i = 0; i < quest->n_objs; i++)
		if (quest->objs[i].sited && !quest->objs[i].undone && !quest->objs[i].taken)
			return TRUE;
	return FALSE;
}

gint
lf_brain_pick_objective(
	const LfBrainQuest *quest,
	const gchar        *pick,
	const gchar        *questor
){
	gint best = -1;
	gint best_rank = G_MAXINT;
	guint i;

	/* no questor known (a story chapter): the person the title starts
	 * with gave it ("Princess Elysana has asked me to bring..."), and
	 * the talk to them is the return, after the work (a run talked to
	 * Elysana 70 times with her robe for Lord Castellian in the pack) */
	if (questor == NULL || *questor == '\0') {
		for (i = 0; i < quest->n_objs && quest->title != NULL; i++)
			if (quest->objs[i].kind == LF_QUEST_OBJECTIVE_TALK_TO && quest->objs[i].target[0] != '\0' &&
			    g_str_has_prefix(quest->title, quest->objs[i].target)) {
				questor = quest->objs[i].target;
				break;
			}
	}
	for (i = 0; i < quest->n_objs; i++) {
		gint rank;

		/* (a delivery without its item: nothing to do for it yet, unless
		 * nothing else has a site) */
		if (!quest->objs[i].sited || quest->objs[i].taken || (quest->objs[i].undone && has_actionable(quest)))
			continue;
		rank = objective_rank(&quest->objs[i], questor);
		if (rank < best_rank) {
			best = (gint)i;
			best_rank = rank;
		}
	}
	/* deliveries to more than one person: the one the journal names
	 * first, who asked for it ("Prince Lhotun of Sentinel has asked
	 * me..."): S0000001's parchment taken to Queen Akorithi first failed
	 * the chapter, the certification hands it to Lhotun */
	if (best >= 0 && quest->objs[best].kind == LF_QUEST_OBJECTIVE_DELIVER && quest->journal != NULL) {
		const gchar *earliest = NULL;
		gint named = -1;

		for (i = 0; i < quest->n_objs; i++) {
			const gchar *at;

			if (!quest->objs[i].sited || quest->objs[i].kind != LF_QUEST_OBJECTIVE_DELIVER ||
			    quest->objs[i].undone || quest->objs[i].taken || quest->objs[i].target[0] == '\0')
				continue;
			at = strstr(quest->journal, quest->objs[i].target);
			if (at != NULL && (earliest == NULL || at < earliest)) {
				earliest = at;
				named = (gint)i;
			}
		}
		if (named >= 0)
			return named;
	}
	/* the model's pick among the objectives of the best kind (a foe
	 * before a talk: a quest's person often comes only once the foe is
	 * dead, X0C00Y00's contact, and a trip to talk first spends the clock) */
	for (i = 0; pick != NULL && i < quest->n_objs; i++)
		if (quest->objs[i].sited && !quest->objs[i].taken && !(quest->objs[i].undone && has_actionable(quest)) &&
		    g_strcmp0(quest->objs[i].text, pick) == 0 &&
		    objective_rank(&quest->objs[i], questor) <= best_rank)
			return (gint)i;
	return best;
}

/* =========================================================================
 * The table
 * ========================================================================= */

/* sets the decision; @why is printf-like */
static void
decide(
	LfBrainAction     *action,
	LfBrainActionKind  kind,
	const gchar       *target,
	const gchar       *extra,
	gint64             number,
	const gchar       *why,
	...
) G_GNUC_PRINTF(6, 7);

static void
decide(
	LfBrainAction     *action,
	LfBrainActionKind  kind,
	const gchar       *target,
	const gchar       *extra,
	gint64             number,
	const gchar       *why,
	...
){
	va_list args;

	action->kind = kind;
	action->target = g_strdup(target);
	action->extra = g_strdup(extra);
	action->number = number;
	va_start(args, why);
	action->why = g_strdup_vprintf(why, args);
	va_end(args);
}

static const LfBrainQuest *
quest_by_uid(
	const LfBrainFacts *facts,
	guint64             uid
){
	guint i;

	for (i = 0; i < facts->n_quests; i++)
		if (facts->quests[i].uid == uid)
			return &facts->quests[i];
	return NULL;
}

static const LfBrainQuest *
quest_by_name(
	const LfBrainFacts *facts,
	const gchar        *name
){
	guint i;

	for (i = 0; i < facts->n_quests; i++)
		if (g_strcmp0(facts->quests[i].quest, name) == 0)
			return &facts->quests[i];
	return NULL;
}

/* a quest's objective names @place (an objective's text "... at @place") */
static gboolean
work_in(
	const LfBrainFacts *facts,
	const gchar        *place
){
	guint i;
	guint k;

	for (i = 0; i < facts->n_quests; i++) {
		const LfBrainQuest *q = &facts->quests[i];

		if (q->objective != NULL && strstr(q->objective, place) != NULL)
			return TRUE;
		for (k = 0; k < q->n_objs; k++)
			if (strstr(q->objs[k].text, place) != NULL)
				return TRUE;
	}
	return FALSE;
}

gboolean
lf_brain_needs_levitate(const LfBrainFacts *facts)
{
	/* the Crux, Shedungent's door, and Scourg Barrow (S0000004: the way
	 * to the King of Worms is a shaft under a tomb, no way back up on
	 * foot; the agent flies back up it) */
	/* (and S0000003, the unicorn horn hunted in Shedungent: two runs
	 * without the spell walked into its wall 150 times) */
	return quest_by_name(facts, "S0000016") != NULL || quest_by_name(facts, "S0000005") != NULL ||
	       quest_by_name(facts, "S0000004") != NULL || quest_by_name(facts, "S0000003") != NULL;
}

gboolean
lf_brain_needs_recall(const LfBrainFacts *facts)
{
	/* Direnni Tower: the way to Medora drops a storey into her chamber,
	 * and no walk leads back out of it (DFU's own teleporter there goes
	 * to a plain model) */
	return work_in(facts, "Direnni Tower");
}

/* the player stands in (or outside) the goal's town */
static gboolean
in_goal_town(
	const LfBrainFacts *facts,
	const LfBrainGoal  *goal
){
	return facts->location != NULL && g_strcmp0(facts->location, lf_brain_goal_town(goal)) == 0;
}

/*
 * get_to_town:
 * The rows that bring the player to @town: out of the building or
 * dungeon first (the travel map opens outside), then the trip.  Returns
 * %TRUE when it decided.
 */
static gboolean
get_to_town(
	const LfBrainFacts *facts,
	const LfBrainGoal  *goal,
	LfBrainAction      *action
){
	if (in_goal_town(facts, goal))
		return FALSE;
	if (facts->space != LF_SPACE_EXTERIOR) {
		decide(action, LF_BRAIN_ACTION_LEAVE, NULL, NULL, 0, "out of %s, to travel to %s",
		       facts->location != NULL && *facts->location != '\0' ? facts->location : "here",
		       lf_brain_goal_town(goal));
		return TRUE;
	}
	decide(action, LF_BRAIN_ACTION_TRAVEL, lf_brain_goal_town(goal), lf_brain_goal_region(goal), 0,
	       "the goal is in %s", lf_brain_goal_town(goal));
	return TRUE;
}

/*
 * wait_for:
 * Time passes until @hour: a player in town by night (or when foes about
 * refused the last rest outside) waits in a tavern (the streets are
 * haunted and nobody rests among the ghosts), else where they stand.
 */
static void
wait_for(
	const LfBrainFacts  *facts,
	const LfBrainMemory *memory,
	gint                 hour,
	const gchar         *why,
	LfBrainAction       *action
){
	/* the streets of a town with a tavern to go into (a dungeon's few
	 * houses have none: a refused rest there is walked away from, then
	 * stood out, by the hands) */
	gboolean streets = facts->in_town && facts->has_tavern && facts->space == LF_SPACE_EXTERIOR;

	/* a region whose standing sends the watch: the hours pass out of
	 * the town, where no person sees the player (a criminal conspiracy
	 * is called only in a town: a run waiting in Ripmarket's streets for
	 * a door's noon was taken to court for 12 days) */
	if (facts->legal_rep < LF_BRAIN_LEGAL_WATCHED && facts->in_town && facts->space == LF_SPACE_EXTERIOR) {
		decide(action, LF_BRAIN_ACTION_WAIT, "out-of-town", NULL, (gint64)(memory->out_of_town % 4),
		       "%s: out of the town first, the watch here arrests (standing %d)", why, facts->legal_rep);
		return;
	}
	if ((facts->night || memory->rest_refused) && streets &&
	    memory->door_fails < LF_BRAIN_DOOR_FAILS) {
		decide(action, LF_BRAIN_ACTION_ENTER, "@tavern", NULL, 0, "%s: the night in a tavern", why);
		return;
	}
	/* "town": a refused rest in the streets sends the next wait indoors;
	 * no tavern to reach: time passes where the player stands */
	decide(action, LF_BRAIN_ACTION_WAIT, NULL,
	       streets && memory->door_fails < LF_BRAIN_DOOR_FAILS ? "town" : NULL, hour, "%s", why);
}

/*
 * play_quest:
 * The quest stage: the run's first objective, through the waypoint when
 * its target is elsewhere, by the objective's own action when the player
 * is there.  An objective tried LF_BRAIN_OBJECTIVE_TRIES times while the
 * quest stays as it is waits for the quest to move (its clocks place
 * people and items later).
 */
static void
play_quest(
	const LfBrainFacts  *facts,
	const LfBrainQuest  *quest,
	const LfBrainMemory *memory,
	guint                abandon,
	LfBrainAction       *action
){
	guint tries;
	gint wake;

	wake = (facts->hour + 6) % 24;
	if (!quest->has_objective) {
		g_autofree gchar *why = g_strdup_printf("%s has nothing to do yet: time passes", quest->title);

		wait_for(facts, memory, wake, why, action);
		return;
	}
	tries = lf_brain_memory_tries(memory, quest->uid, quest->task, quest->kind);
	/* in a building, the walk to its person finds no path twice: out and
	 * in again, the arrival at its door (a run in The Nhej Residence of
	 * Mesehret met no path to Soger 60 times, waited and loaded, and
	 * S0000010's clock ran out); a few stalls' worth only */
	if (facts->space == LF_SPACE_INTERIOR && memory->last_failed != NULL && memory->same_failures >= 2 &&
	    strstr(memory->last_failed, "follow-waypoint: no path") != NULL && memory->left_in_vain < 2 &&
	    quest->objective != NULL) {
		g_autofree gchar *key = g_strdup_printf("stall:%s", quest->objective);

		if (GPOINTER_TO_UINT(g_hash_table_lookup(memory->bare_tries, key)) < LF_BRAIN_STALLS_FOR_DAYS) {
			decide(action, LF_BRAIN_ACTION_LEAVE, NULL, NULL, 0, "'%s': no path in here: out, and in again at the door",
			       quest->objective);
			return;
		}
	}
	/* given up (stalled too often, or a trap): no more tries, the day's
	 * waits outside until the run ends */
	{
		g_autofree gchar *key = g_strdup_printf("stall:%s", quest->objective);

		/* only the goal's own run (guild or level work: its clock ends
		 * it); the story's steps have no clock and are never given up */
		if (quest->uid == facts->goal_uid &&
		    GPOINTER_TO_UINT(g_hash_table_lookup(memory->bare_tries, key)) >= abandon)
			tries = MAX(tries, LF_BRAIN_OBJECTIVE_TRIES);
	}
	/* on the days' waits already (stalled LF_BRAIN_STALLS_FOR_DAYS times):
	 * a try a day is enough (the walk and the meeting) (a mute Medora was walked to three times a
	 * day, each down into her chamber and Recalled out of it, for her
	 * chapter's 30 days) */
	/* ... and past twice that, a try every third day (the walk down
	 * Direnni Tower to Medora took the most of each day's turn) */
	if (tries < LF_BRAIN_OBJECTIVE_TRIES && quest->objective != NULL) {
		g_autofree gchar *key = g_strdup_printf("stall:%s", quest->objective);
		guint stalled = GPOINTER_TO_UINT(g_hash_table_lookup(memory->bare_tries, key));

		/* (two: the walk there is a try, then the meeting itself; with one
		 * the brain left after the walk and never met Medora) */
		if ((tries >= 2 && stalled >= LF_BRAIN_STALLS_FOR_DAYS) ||
		    (stalled >= 2 * LF_BRAIN_STALLS_FOR_DAYS && stalled % LF_BRAIN_STALLS_FOR_DAYS != 0))
			tries = LF_BRAIN_OBJECTIVE_TRIES;
	}
	if (tries >= LF_BRAIN_OBJECTIVE_TRIES) {
		g_autofree gchar *key = g_strdup_printf("stall:%s", quest->objective);
		g_autofree gchar *why = NULL;
		guint stalls = GPOINTER_TO_UINT(g_hash_table_lookup(memory->bare_tries, key));

		/* stalled on it again and again (a target no walk reaches): out
		 * of the dungeon first (no rest is had among its foes), then a day
		 * at a time, so the quest's own clock ends the run sooner; a
		 * building is no dungeon (by night the waits go back into a tavern) */
		if (stalls >= LF_BRAIN_STALLS_FOR_DAYS && facts->space == LF_SPACE_DUNGEON && memory->left_in_vain < 2) {
			decide(action, LF_BRAIN_ACTION_LEAVE, NULL, NULL, 0, "'%s' out of reach: out, to wait for the quest's end",
			       quest->objective);
			return;
		}
		/* (a day: the same hour came out as one hour's wait, a given-up
		 * guild run waited out hour by hour, 173 times) */
		if (stalls >= LF_BRAIN_STALLS_FOR_DAYS)
			wake = (facts->hour + 23) % 24;
		/* (a day's wait that would end at night ends at noon: started at
		 * night, the day's waits kept the night, an hour earlier each, and
		 * Princess Elysana's audience never came: 40 days of it) */
		if (stalls >= LF_BRAIN_STALLS_FOR_DAYS && (wake < 8 || wake >= 20))
			wake = 12;
		why = g_strdup_printf("'%s' tried %u times: time passes for the quest to move (%u)",
		                      quest->objective, tries, stalls + 1);
		wait_for(facts, memory, wake, why, action);
		return;
	}
	/* the person's building is locked at this hour: a lock picked for a
	 * talk is a crime (breaking and entering), so time passes until noon */
	if (quest->site_locked &&
	    (quest->step == LF_QUEST_WAYPOINT_STEP_EXIT || quest->step == LF_QUEST_WAYPOINT_STEP_ENTER)) {
		g_autofree gchar *why = g_strdup_printf("'%s': the doors are locked: wait for noon", quest->objective);

		wait_for(facts, memory, 12, why, action);
		return;
	}
	switch (quest->step) {
	case LF_QUEST_WAYPOINT_STEP_TRAVEL:
	case LF_QUEST_WAYPOINT_STEP_EXIT:
	case LF_QUEST_WAYPOINT_STEP_ENTER:
		decide(action, LF_BRAIN_ACTION_FOLLOW, quest->label, NULL, (gint64)quest->uid,
		       "'%s': %s", quest->objective, quest->label != NULL ? quest->label : "the waypoint");
		return;
	case LF_QUEST_WAYPOINT_STEP_NONE: {
		/* no site known yet: a place to be told about, a person not placed */
		g_autofree gchar *why = g_strdup_printf("'%s' has no site yet: time passes", quest->objective);

		wait_for(facts, memory, wake, why, action);
		return;
	}
	case LF_QUEST_WAYPOINT_STEP_TARGET:
	case LF_QUEST_WAYPOINT_STEP_HERE:
	case LF_QUEST_WAYPOINT_STEP_AREA:
	default:
		break;
	}
	switch (quest->kind) {
	case LF_QUEST_OBJECTIVE_TALK_TO:
	case LF_QUEST_OBJECTIVE_DELIVER:
		decide(action, LF_BRAIN_ACTION_MEET, quest->target, quest->task, (gint64)quest->uid,
		       "'%s'", quest->objective);
		return;
	case LF_QUEST_OBJECTIVE_FIND_ITEM:
	case LF_QUEST_OBJECTIVE_GET_ITEM:
		decide(action, LF_BRAIN_ACTION_TAKE, quest->target, quest->task, (gint64)quest->uid,
		       "'%s'", quest->objective);
		return;
	case LF_QUEST_OBJECTIVE_DEFEAT:
	case LF_QUEST_OBJECTIVE_WOUND:
	case LF_QUEST_OBJECTIVE_FIND_FOE:
	case LF_QUEST_OBJECTIVE_CLEAR_LEVEL:
		decide(action, LF_BRAIN_ACTION_DEFEAT, quest->target, quest->task, (gint64)quest->uid,
		       "'%s'", quest->objective);
		return;
	case LF_QUEST_OBJECTIVE_LEAVE_ITEM:
		decide(action, LF_BRAIN_ACTION_DROP, quest->target, quest->task, (gint64)quest->uid,
		       "'%s'", quest->objective);
		return;
	case LF_QUEST_OBJECTIVE_GO_TO:
	default:
		/* there: the place's condition sees the player on its next tick */
		decide(action, LF_BRAIN_ACTION_FOLLOW, quest->label, quest->task, (gint64)quest->uid,
		       "'%s': at the place", quest->objective);
		return;
	}
}

/* the guild the main quest's level gates are met in: its work's fights
 * raise the skills, the rests raise the level, its lessons the skills */
static const LfBrainGoal level_guild = {
	LF_BRAIN_GOAL_GUILD, (gchar *)"guild:The Fighters Guild", (gchar *)"The Fighters Guild", NULL, NULL
};

/*
 * guild_stages:
 * Joining the goal's guild through its service, then its work: the hall
 * by day, the service, a member's offer.  Returns the stage.
 */
/* defined below (the goal's run stalled on until given up) */
static gboolean
work_given_up(
	const LfBrainFacts  *facts,
	const LfBrainMemory *memory,
	guint                abandon
);

static const gchar *
guild_stages(
	const LfBrainFacts  *facts,
	const LfBrainGoal   *goal,
	const LfBrainMemory *memory,
	LfBrainAction       *action
){
	/* the level work in any town with the guild's hall (one guild, its
	 * halls in every city): a run walked 16 days between Wayrest's court
	 * and Daggerfall's hall, again and again, without the gold for the
	 * crossing */
	if (!(goal == &level_guild && (facts->in_hall || (facts->has_hall && (facts->in_town ||
	                                                                     facts->space == LF_SPACE_INTERIOR)))) &&
	    get_to_town(facts, goal, action))
		return "travel";
	if (!facts->in_hall) {
		/* by night a walk to the door that failed (the streets' ghosts in
		 * the way, blades do not touch them) waits for the day as well */
		if (!facts->hall_open || (facts->night && memory->door_fails > 0)) {
			g_autofree gchar *why = g_strdup_printf(facts->hall_open ? "%s by night: wait for noon"
			                                                         : "%s is closed: wait for noon", goal->name);

			wait_for(facts, memory, 12, why, action);
			return "wait-for-the-hall";
		}
		if (facts->space != LF_SPACE_EXTERIOR) {
			decide(action, LF_BRAIN_ACTION_LEAVE, NULL, NULL, 0, "out, to the door of %s", goal->name);
			return "to-the-hall";
		}
		decide(action, LF_BRAIN_ACTION_ENTER, goal->name, NULL, 0, "the hall of %s", goal->name);
		return "to-the-hall";
	}
	if (!facts->member) {
		/* a temple that would not take the player: gifts until the
		 * standing rises (Temple donations), then the service again */
		if (memory->join_refused && facts->temple && facts->reputation < 0 && facts->gold >= LF_BRAIN_DONATION) {
			decide(action, LF_BRAIN_ACTION_DONATE, goal->name, NULL, LF_BRAIN_DONATION,
			       "a gift to %s for its standing (%d)", goal->name, facts->reputation);
			return "donate";
		}
		/* a guild that would not take the player (its standing fell with
		 * a failed run): its work for non-members raises the standing;
		 * nobody with work today, a day passes */
		if (memory->join_refused && !facts->temple && facts->reputation < 0) {
			if (memory->work_failed_day == facts->day) {
				wait_for(facts, memory, (facts->hour + 8) % 24, "no work for a non-member today: time passes",
				         action);
				return "wait-for-work";
			}
			decide(action, LF_BRAIN_ACTION_ASK_WORK, goal->name, NULL, facts->faction,
			       "work from %s for its standing (%d)", goal->name, facts->reputation);
			return "ask-for-work";
		}
		decide(action, LF_BRAIN_ACTION_JOIN, goal->name, NULL, facts->faction, "join %s", goal->name);
		return "join";
	}
	/* the level stage: a lesson first when one is due (a skill of the
	 * class rises; the level follows the skills) */
	if (goal == &level_guild && facts->train_skill >= 0 &&
	    (memory->trained_at < 0 || facts->game_seconds - memory->trained_at >= LF_BRAIN_TRAIN_COOLDOWN)) {
		decide(action, LF_BRAIN_ACTION_TRAIN, goal->name, NULL, facts->train_skill,
		       "a lesson at %s toward level %d", goal->name, facts->level + 1);
		return "train";
	}
	/* the level stage with its work still running (a lesson was due but
	 * none could be had): back to the work, no second one */
	if (goal == &level_guild && facts->goal_uid != 0 && facts->goal_status == 1 &&
	    quest_by_uid(facts, facts->goal_uid) != NULL &&
	    (!work_given_up(facts, memory, LF_BRAIN_STALLS_ABANDON_WORK) || memory->work_failed_day == facts->day)) {
		play_quest(facts, quest_by_uid(facts, facts->goal_uid), memory, LF_BRAIN_STALLS_ABANDON_WORK, action);
		return "level-quest";
	}
	decide(action, LF_BRAIN_ACTION_ASK_WORK, goal->name, NULL, facts->faction, "work from %s", goal->name);
	return "ask-for-work";
}

/*
 * initiation_stages:
 * A guild that finds the player (the Thieves Guild, the Dark
 * Brotherhood): the crimes it counts, in its town, until it means to
 * write; then time passes outside by day until its letter comes (the
 * quest then starts itself and the quest stage plays it).
 */
static const gchar *
initiation_stages(
	const LfBrainFacts     *facts,
	const LfBrainJudgments *judgments,
	const LfBrainGoal      *goal,
	const LfBrainMemory    *memory,
	LfBrainAction          *action
){
	/* the guild means to write, and the crimes sank this region's
	 * standing until its watch arrests the player in any of its towns
	 * (a criminal conspiracy: r196's courts took the initiation's
	 * clock): the letter is waited for in the nearest town of a region
	 * whose standing does not, where the initiation is then sited */
	if (facts->crime_letter && facts->legal_rep < LF_BRAIN_LEGAL_WATCHED && facts->clean_town[0] != '\0') {
		if (facts->space != LF_SPACE_EXTERIOR) {
			decide(action, LF_BRAIN_ACTION_LEAVE, NULL, NULL, 0, "out, to wait for the letter in %s",
			       facts->clean_town);
			return "streets";
		}
		decide(action, LF_BRAIN_ACTION_TRAVEL, facts->clean_town, facts->clean_town_region, 0,
		       "the watch here arrests (standing %d): the letter is waited for in %s", facts->legal_rep,
		       facts->clean_town);
		return "travel";
	}
	/* the crimes in the nearest town or village, whose edge a pursuit
	 * is walked out of (the goal's city has walls); waiting for the
	 * letter elsewhere, the goal's town is not gone back to */
	if (!facts->crime_letter && facts->crime_town[0] != '\0') {
		if (g_strcmp0(facts->location, facts->crime_town) != 0) {
			if (facts->space != LF_SPACE_EXTERIOR) {
				decide(action, LF_BRAIN_ACTION_LEAVE, NULL, NULL, 0, "out, to travel to %s for the crimes",
				       facts->crime_town);
				return "streets";
			}
			decide(action, LF_BRAIN_ACTION_TRAVEL, facts->crime_town, facts->crime_town_region, 0,
			       "%s, a town without walls, for the crimes %s counts", facts->crime_town, goal->name);
			return "travel";
		}
	} else if (!facts->crime_letter && get_to_town(facts, goal, action)) {
		return "travel";
	}
	/* the streets are empty by night: the night in a tavern first */
	if (facts->hour < 8 || facts->hour >= 17) {
		if (facts->in_tavern) {
			decide(action, LF_BRAIN_ACTION_WAIT, NULL, NULL, 9, "the night in the tavern");
			return "crimes";
		}
		if (facts->space == LF_SPACE_EXTERIOR) {
			wait_for(facts, memory, 9, "the streets are empty by night: wait for the day", action);
			return "crimes";
		}
	}
	if (facts->space != LF_SPACE_EXTERIOR) {
		decide(action, LF_BRAIN_ACTION_LEAVE, NULL, NULL, 0, "out into the streets of %s", lf_brain_goal_town(goal));
		return "streets";
	}
	/* its letter came and its initiation ended without the player in
	 * the guild: the guild writes once */
	if (facts->invite_sent && (facts->goal_uid == 0 || facts->goal_status == 3)) {
		decide(action, LF_BRAIN_ACTION_FAIL, NULL, NULL, 0, "%s wrote once and its initiation was lost", goal->name);
		return "lost";
	}
	if (facts->crime_letter) {
		g_autofree gchar *why = g_strdup_printf("%s means to write: wait outside by day", goal->name);

		wait_for(facts, memory, MIN(facts->hour + 4, 17), why, action);
		return "wait-for-the-letter";
	}
	if (judgments->crime == NULL) {
		decide(action, LF_BRAIN_ACTION_NONE, NULL, NULL, 0, "which crime %s counts: asked", goal->name);
		return "crimes";
	}
	if (*judgments->crime == '\0') {
		decide(action, LF_BRAIN_ACTION_FAIL, NULL, NULL, 0, "no crime makes %s write", goal->name);
		return "crimes";
	}
	decide(action, LF_BRAIN_ACTION_CRIME, judgments->crime, NULL, facts->crime_tally,
	       "%s counts %s (tally %d)", goal->name, judgments->crime, facts->crime_tally);
	return "crimes";
}

/*
 * daedra_stages:
 * A Daedra Prince's quest: the coven of the witches who summon it (the
 * Glenmoril Witches always summon Hircine), its dungeon, one of its
 * witches and her service, the Prince's offer; then its quest.
 */
static const gchar *
daedra_stages(
	const LfBrainFacts  *facts,
	const LfBrainGoal   *goal,
	const LfBrainMemory *memory,
	const LfBrainQuest  *quest,
	LfBrainAction       *action
){
	if (quest != NULL && facts->goal_uid != 0 && facts->goal_status == 1) {
		play_quest(facts, quest, memory, LF_BRAIN_STALLS_ABANDON, action);
		return "quest";
	}
	/* the Prince answered once and his quest was lost: he does not answer
	 * again (DFU's summoned-before) */
	if (g_strcmp0(memory->last_failed, "summon: summoned-before") == 0 && facts->goal_status != 2) {
		decide(action, LF_BRAIN_ACTION_FAIL, NULL, NULL, 0, "%s answered once and the quest was lost", goal->name);
		return "lost";
	}
	if (facts->summoner <= 0 || facts->coven[0] == '\0') {
		decide(action, LF_BRAIN_ACTION_FAIL, NULL, NULL, 0, "no coven summons %s", goal->name);
		return "coven";
	}
	if (g_strcmp0(facts->location, facts->coven) != 0) {
		if (facts->space != LF_SPACE_EXTERIOR) {
			decide(action, LF_BRAIN_ACTION_LEAVE, NULL, NULL, 0, "out, to travel to %s", facts->coven);
			return "travel";
		}
		decide(action, LF_BRAIN_ACTION_TRAVEL, facts->coven, facts->coven_region, 0, "the coven of %s",
		       goal->name);
		return "travel";
	}
	if (facts->witch != 0) {
		decide(action, LF_BRAIN_ACTION_SUMMON, goal->name, NULL, facts->witch, "a witch of %s summons %s",
		       facts->coven, goal->name);
		return "summon";
	}
	/* the witches stand outside their coven; a dungeon of it is entered
	 * when the coven has one and nobody is about outside */
	if (facts->space == LF_SPACE_EXTERIOR && facts->n_people == 0 && memory->idle_waits >= 2) {
		decide(action, LF_BRAIN_ACTION_ENTER, "@dungeon", NULL, 0, "into %s", facts->coven);
		return "coven";
	}
	wait_for(facts, memory, (facts->hour + 6) % 24, "no witch about: time passes", action);
	return "coven";
}

/*
 * opening_stages:
 * The opening (and the main quest's beginning): out of Privateer's Hold,
 * to Daggerfall, the days in the streets and the nights in a tavern
 * until Brisienna's letter tells where she waits, then her quest.
 */
static const gchar *
opening_stages(
	const LfBrainFacts  *facts,
	const LfBrainGoal   *goal,
	const LfBrainMemory *memory,
	const LfBrainQuest  *quest,
	LfBrainAction       *action
){
	if (facts->location != NULL && g_strcmp0(facts->location, "Privateer's Hold") == 0) {
		if (facts->space != LF_SPACE_EXTERIOR) {
			decide(action, LF_BRAIN_ACTION_LEAVE, NULL, NULL, 0, "out of Privateer's Hold");
			return "leave-the-hold";
		}
	}
	/* Brisienna's quest points somewhere once her letter came */
	if (quest != NULL && quest->has_objective && quest->step != LF_QUEST_WAYPOINT_STEP_NONE) {
		play_quest(facts, quest, memory, LF_BRAIN_STALLS_ABANDON, action);
		return "quest";
	}
	if (get_to_town(facts, goal, action))
		return "travel";
	/* the letter's courier finds the player in the streets by day */
	if (facts->night) {
		if (facts->in_tavern) {
			decide(action, LF_BRAIN_ACTION_WAIT, NULL, NULL, 8, "the night in the tavern");
			return "wait-for-news";
		}
		wait_for(facts, memory, 8, "wait for the day", action);
		return "wait-for-news";
	}
	if (facts->space == LF_SPACE_INTERIOR) {
		/* sent in by foes about: a stretch indoors before the streets again */
		if (memory->rest_refused) {
			decide(action, LF_BRAIN_ACTION_WAIT, NULL, NULL, MIN(facts->hour + 4, 17),
			       "foes about outside: a while in the tavern");
			return "wait-for-news";
		}
		decide(action, LF_BRAIN_ACTION_LEAVE, NULL, NULL, 0, "out into the streets by day for news");
		return "wait-for-news";
	}
	/* by day the courier looks for the player in the streets: a rest the
	 * foes about refuse is standing there instead (no "town" extra, the
	 * hands' stand), never a tavern */
	if (!facts->night && facts->space == LF_SPACE_EXTERIOR) {
		decide(action, LF_BRAIN_ACTION_WAIT, NULL, NULL, MIN(facts->hour + 4, 17),
		       "wait in %s by day for news", lf_brain_goal_town(goal));
		return "wait-for-news";
	}
	{
		g_autofree gchar *why = g_strdup_printf("wait in %s by day for news", lf_brain_goal_town(goal));

		wait_for(facts, memory, MIN(facts->hour + 4, 17), why, action);
	}
	return "wait-for-news";
}

/*
 * sell_loot:
 * The loot carried (unworn weapons and armour) sold in a store by day,
 * once a game day, when @short_of_gold (a lesson the purse cannot pay,
 * a trip's passage refused for its price): out to the streets, the
 * nearest store, the sale.  TRUE when it decided.
 */
static gboolean
sell_loot(
	const LfBrainFacts  *facts,
	const LfBrainMemory *memory,
	gboolean             short_of_gold,
	const gchar         *what_for,
	LfBrainAction       *action
){
	if (!short_of_gold || facts->loot_value < LF_BRAIN_LOOT_TO_SELL || facts->night ||
	    memory->sold_day == facts->day ||
	    !(facts->in_store || facts->in_town || facts->space == LF_SPACE_INTERIOR))
		return FALSE;
	if (facts->in_store) {
		decide(action, LF_BRAIN_ACTION_SELL, NULL, NULL, 0, "the loot (%d gold) for %s", facts->loot_value, what_for);
		return TRUE;
	}
	if (facts->space != LF_SPACE_EXTERIOR) {
		decide(action, LF_BRAIN_ACTION_LEAVE, NULL, NULL, 0, "out, to a store");
		return TRUE;
	}
	decide(action, LF_BRAIN_ACTION_ENTER, "@store", NULL, 0, "a store for the loot (%d gold)", facts->loot_value);
	return TRUE;
}

/*
 * cure_stages:
 * A disease carried (a werebeast's bite infects: three days later the
 * player is a lycanthrope, and the story's people give a beast no
 * answer): a temple's cure by day, in this town's temple or
 * Daggerfall's.  Nothing when the purse cannot pay (the loan and the
 * loot come first) or by night.  TRUE when it decided.
 */
static gboolean
cure_stages(
	const LfBrainFacts  *facts,
	const LfBrainMemory *memory,
	LfBrainAction       *action
){
	if (facts->diseases <= 0 || memory->door_fails >= LF_BRAIN_DOOR_FAILS ||
	    facts->gold < LF_BRAIN_CURE_PRICE * facts->diseases)
		return FALSE;
	/* set out for a cure on LF_BRAIN_CURE_TRIES days and none had (a
	 * temple shut, the trips lost the days): the goal goes on for two
	 * days before the next try */
	if (!facts->in_temple && memory->cure_tries >= LF_BRAIN_CURE_TRIES && memory->cure_day >= 0 &&
	    facts->day - memory->cure_day < 2 && facts->day != memory->cure_day)
		return FALSE;
	/* by night the temples are shut: in a town that has one, the morning
	 * is waited for (a bite becomes a curse in three days; the goal's
	 * work would take the player away first) */
	if (facts->night) {
		if ((facts->in_town && facts->has_temple) || facts->in_tavern) {
			wait_for(facts, memory, 8, "the temple by day for a cure", action);
			return TRUE;
		}
		return FALSE;
	}
	/* the cure refused in a temple today (its price is more than the
	 * purse: a temple's quality and the holidays set it): not again
	 * today, nor a walk back into it (a run went in and out of a temple
	 * thousands of times in an hour) */
	if (memory->cure_refused_day == facts->day)
		return FALSE;
	if (facts->in_temple) {
		decide(action, LF_BRAIN_ACTION_CURE, NULL, NULL, 0, "%d diseases: the temple's cure", facts->diseases);
		return TRUE;
	}
	if (facts->space == LF_SPACE_DUNGEON)
		return FALSE;
	if (facts->space != LF_SPACE_EXTERIOR) {
		decide(action, LF_BRAIN_ACTION_LEAVE, NULL, NULL, 0, "out, to a temple for a cure");
		return TRUE;
	}
	if (facts->in_town && facts->has_temple) {
		decide(action, LF_BRAIN_ACTION_ENTER, "@temple", NULL, 0, "a temple for a cure");
		return TRUE;
	}
	decide(action, LF_BRAIN_ACTION_TRAVEL, "Daggerfall", "Daggerfall", 0, "Daggerfall's temples for a cure");
	return TRUE;
}

/* the town's shops had no weapon of the metal needed (lf-brain.c) */
static gboolean
weaponless(
	const LfBrainMemory *memory,
	const gchar         *town
){
	g_autofree gchar *key = NULL;

	if (town == NULL || *town == '\0')
		return FALSE;
	key = g_strdup_printf("weaponless:%s", town);
	return g_hash_table_contains(memory->bare_tries, key);
}

/* a story chapter's objective is a foe to defeat: the errands far off
 * for a weapon that hurts it are the chapter's (a Lich long dead sent a
 * run to Daggerfall's shops and back while S0000010's long shirt waited
 * in Castle Llugwych, eight days a way, until its clock ran out) */
/* defined below (a run of the main quest's chapters) */
static gboolean
is_chapter(const LfBrainQuest *quest);

static gboolean
chapter_foe_running(const LfBrainFacts *facts)
{
	guint i;

	for (i = 0; i < facts->n_quests; i++)
		if (is_chapter(&facts->quests[i]) && facts->quests[i].has_objective &&
		    facts->quests[i].kind == LF_QUEST_OBJECTIVE_DEFEAT)
			return TRUE;
	return FALSE;
}

/* a spell of the book that harms a foe can be cast at full magicka (or
 * under god mode, which casts whatever the cost): the foe a weapon does
 * not hurt is fought with it, no errand for a weapon (two trips to small
 * towns without silver cost Hircine's quest its clock, r196) */
static gboolean
harm_castable(const LfBrainFacts *facts)
{
	guint i;

	for (i = 0; i < facts->n_spells; i++)
		if (facts->spells[i].harms && (facts->god_mode || facts->spells[i].cost <= facts->max_magicka_points))
			return TRUE;
	return FALSE;
}

/*
 * weapon_stages:
 * A foe met that the weapon cannot hurt (a wraith, a werebeast: silver
 * at the least, MinMetalToHit) and a purse for better: by day, in a town
 * with a smith or a store, the shop and the best weapon of that
 * material or better (once a day; a shop without one ends the day's
 * try).  TRUE when it decided.
 */
static gboolean
weapon_stages(
	const LfBrainFacts  *facts,
	const LfBrainMemory *memory,
	LfBrainAction       *action
){
	gboolean quest_foe;

	if (memory->need_metal <= 0 || facts->weapon_material >= memory->need_metal ||
	    facts->gold < LF_BRAIN_WEAPON_GOLD || memory->weapon_day == facts->day ||
	    memory->door_fails >= LF_BRAIN_DOOR_FAILS)
		return FALSE;
	/* by night in a town whose shops were not tried yet (a great city the
	 * trip for the weapon reached at dusk): the morning there, not the
	 * chapter's trip back (a run went to and fro between Sentinel and
	 * Daggerfall, eleven days a way, and never saw a shop open) */
	if (facts->night) {
		if (chapter_foe_running(facts) && facts->in_town && facts->has_weapon_shop && !weaponless(memory, facts->location) &&
		    facts->space != LF_SPACE_DUNGEON && !facts->vampire) {
			wait_for(facts, memory, 8, "the shops' morning, for a better weapon", action);
			return TRUE;
		}
		return FALSE;
	}
	/* refused for its weight: the loot sold here first (a run carried so
	 * much that the weapon it went to buy did not fit) */
	/* (wherever the player stands: the store's errand first, or the
	 * weapon shop's door and the way out to the store took turns, 146
	 * times) */
	if (g_hash_table_contains(memory->bare_tries, "weapon-heavy") && memory->sold_day != facts->day &&
	    sell_loot(facts, memory, TRUE, "room for a better weapon", action))
		return TRUE;
	/* ... then the gold past LF_BRAIN_PURSE_KEEP into the bank (gold
	 * weighs: 400 pieces a kilogram), by day */
	if (g_hash_table_contains(memory->bare_tries, "weapon-heavy") && facts->gold > LF_BRAIN_PURSE_KEEP &&
	    !facts->night && (facts->in_bank || facts->in_town || facts->space == LF_SPACE_INTERIOR) &&
	    (facts->in_bank || memory->door_fails < LF_BRAIN_DOOR_FAILS)) {
		if (facts->in_bank)
			decide(action, LF_BRAIN_ACTION_DEPOSIT, NULL, NULL, facts->gold - LF_BRAIN_PURSE_KEEP,
			       "%d gold into the bank: room for a better weapon", facts->gold - LF_BRAIN_PURSE_KEEP);
		else if (facts->space != LF_SPACE_EXTERIOR)
			decide(action, LF_BRAIN_ACTION_LEAVE, NULL, NULL, 0, "out, to a bank");
		else
			decide(action, LF_BRAIN_ACTION_ENTER, "@bank", NULL, 0, "a bank for the purse's weight");
		return TRUE;
	}
	if (facts->in_shop) {
		decide(action, LF_BRAIN_ACTION_BUY_WEAPON, NULL, NULL, memory->need_metal,
		       "a weapon its foes feel (material %d)", memory->need_metal);
		return TRUE;
	}
	/* a quest's own foe wants the metal (Hircine's wereboar: silver):
	 * known from the log, so the weapon is bought before the trip, from
	 * wherever the quest was given (a coven is no town: r195's runs went
	 * to the wereboar with iron, 1520 swings missed and the clock ran
	 * out) */
	/* ... never while foes are near or a trip was refused for them (a
	 * Daedra Lord the summoning called stood by, and r196 asked the
	 * refused trip 400 times) */
	quest_foe = facts->quest_foe_metal > MAX(facts->weapon_material, 0) && facts->space != LF_SPACE_DUNGEON &&
	            facts->n_foes == 0 && memory->trips_blocked == 0 && !harm_castable(facts);
	if (!quest_foe && (facts->space == LF_SPACE_DUNGEON || !(facts->in_town || facts->space == LF_SPACE_INTERIOR)))
		return FALSE;
	/* this town's shops had none of the metal: the next of the great
	 * cities whose shops were not tried yet (their stores stock the
	 * better metals) */
	/* ... the nearest town not found weaponless (a great city may lie
	 * days away: r195's run to Daggerfall for silver took five, and
	 * Hircine's clock ran out on the way) */
	if (quest_foe && !facts->in_town && facts->space != LF_SPACE_INTERIOR && facts->shop_town[0] != '\0') {
		decide(action, LF_BRAIN_ACTION_TRAVEL, facts->shop_town, facts->shop_town_region, 0,
		       "%s's shops for a weapon of material %d", facts->shop_town, memory->need_metal);
		return TRUE;
	}
	if (weaponless(memory, facts->location) || !facts->has_weapon_shop ||
	    (quest_foe && !facts->in_town && facts->space != LF_SPACE_INTERIOR)) {
		static const gchar *const cities[][2] = {
			{ "Daggerfall", "Daggerfall" }, { "Wayrest", "Wayrest" }, { "Sentinel", "Sentinel" }
		};
		guint c;

		if (!chapter_foe_running(facts) && !quest_foe)
			return FALSE;

		for (c = 0; c < G_N_ELEMENTS(cities); c++) {
			if (g_strcmp0(cities[c][0], facts->location) == 0 || weaponless(memory, cities[c][0]))
				continue;
			if (facts->space != LF_SPACE_EXTERIOR) {
				decide(action, LF_BRAIN_ACTION_LEAVE, NULL, NULL, 0, "out, to travel to %s for a better weapon",
				       cities[c][0]);
				return TRUE;
			}
			decide(action, LF_BRAIN_ACTION_TRAVEL, cities[c][0], cities[c][1], 0,
			       "%s's shops for a weapon of material %d", cities[c][0], memory->need_metal);
			return TRUE;
		}
		return FALSE;
	}
	if (facts->space != LF_SPACE_EXTERIOR) {
		decide(action, LF_BRAIN_ACTION_LEAVE, NULL, NULL, 0, "out, to a shop for a better weapon");
		return TRUE;
	}
	decide(action, LF_BRAIN_ACTION_ENTER, "@weapons", NULL, 0, "a shop for a better weapon");
	return TRUE;
}

/*
 * spell_stages:
 * A standard spell the story needs (Levitate crosses the Crux and
 * reaches Shedungent's door; Recall leaves Medora's chamber; @key its
 * one effect, @label its name), bought where anyone may buy spells
 * (the Mages Guild's "buy-spells-mages", any rank): in its hall the
 * purchase; out of the building, into the town's hall; without one in
 * this town, Daggerfall's.  Nothing when the spellbook has it, or the
 * purse cannot pay (the loot and the loan come first, as for a trip),
 * or by night away from a town with a hall; in one, its hours (11 ..
 * 23) are waited for.  TRUE when it decided.
 */
static gboolean
spell_stages(
	const LfBrainFacts  *facts,
	const LfBrainMemory *memory,
	const gchar         *key,
	const gchar         *label,
	gboolean             has,
	gint                 price,
	LfBrainAction       *action
){
	g_autofree gchar *shut_why = g_strdup_printf("the Mages Guild is shut: wait for noon, for %s", label);
	/* the halls keep 11 .. 23 (BUILDINGS: every guild hall's hours) */
	gboolean shut = facts->hour < 11 || facts->hour >= 22;

	if (has || memory->door_fails >= LF_BRAIN_DOOR_FAILS || (price > 0 && facts->gold < price))
		return FALSE;
	/* out of a town with a Mages Guild by night: the chapter goes on
	 * until a town's day (in one, its castle included, the hall's hours
	 * are waited for) */
	if (facts->night && !facts->has_mages_hall && !facts->in_mages_hall)
		return FALSE;
	if (facts->in_mages_hall) {
		decide(action, LF_BRAIN_ACTION_BUY_SPELL, key, NULL, price, "%s for the story (%d gold)", label, price);
		return TRUE;
	}
	/* the town's hall shut: its hours waited for where the player is,
	 * indoors too (out of the tavern for the hall, back into it for the
	 * night: a run went in and out 651 times) */
	if (facts->has_mages_hall && shut && facts->space != LF_SPACE_EXTERIOR && facts->space != LF_SPACE_DUNGEON) {
		decide(action, LF_BRAIN_ACTION_WAIT, NULL, NULL, 12, "%s", shut_why);
		return TRUE;
	}
	if (facts->space != LF_SPACE_EXTERIOR) {
		decide(action, LF_BRAIN_ACTION_LEAVE, NULL, NULL, 0, "out, to the Mages Guild for %s", label);
		return TRUE;
	}
	if (facts->in_town && facts->has_mages_hall) {
		/* its door shut before 11 (a run tried it at 10, three times,
		 * and gave the spell up): the hall's hours waited for */
		if (shut) {
			wait_for(facts, memory, 12, shut_why, action);
			return TRUE;
		}
		decide(action, LF_BRAIN_ACTION_ENTER, "The Mages Guild", NULL, 0, "the Mages Guild for %s", label);
		return TRUE;
	}
	decide(action, LF_BRAIN_ACTION_TRAVEL, "Daggerfall", "Daggerfall", 0, "Daggerfall's Mages Guild for %s", label);
	return TRUE;
}

/*
 * borrow_gold:
 * No loot left to sell and the purse still short (@short_of_gold): a loan
 * of the region's bank (one a region; none after a default), by day: out
 * to the streets, the nearest bank, the loan.  TRUE when it decided.
 */
static gboolean
borrow_gold(
	const LfBrainFacts  *facts,
	const LfBrainMemory *memory,
	gboolean             short_of_gold,
	LfBrainAction       *action
){
	/* the bank's doors failed in a row (shut at this hour): not now */
	if (!short_of_gold || facts->loan != 0 || facts->night ||
	    (!facts->in_bank && memory->door_fails >= LF_BRAIN_DOOR_FAILS) ||
	    !(facts->in_bank || facts->in_town || facts->space == LF_SPACE_INTERIOR))
		return FALSE;
	if (facts->in_bank) {
		decide(action, LF_BRAIN_ACTION_BORROW, NULL, NULL, LF_BRAIN_LOAN, "a loan of %d gold", LF_BRAIN_LOAN);
		return TRUE;
	}
	if (facts->space != LF_SPACE_EXTERIOR) {
		decide(action, LF_BRAIN_ACTION_LEAVE, NULL, NULL, 0, "out, to a bank");
		return TRUE;
	}
	decide(action, LF_BRAIN_ACTION_ENTER, "@bank", NULL, 0, "a bank for a loan");
	return TRUE;
}

/*
 * level_stages:
 * The story waits for a level ("Reach level 3", S0000999): the Fighters
 * Guild's work in Daggerfall, again and again (its run is the brain's
 * goal run while it lasts), the rests between raising the level.
 */
static const gchar *
level_stages(
	const LfBrainFacts  *facts,
	const LfBrainMemory *memory,
	LfBrainAction       *action
){
	const LfBrainQuest *work = facts->goal_uid != 0 ? quest_by_uid(facts, facts->goal_uid) : NULL;
	/* (only in the guild's town: no trip back from the work's place) */
	gboolean lesson_due = facts->member && facts->train_price > 0 && !facts->night &&
	                      (facts->in_hall || (facts->has_hall && (facts->in_town || facts->space == LF_SPACE_INTERIOR))) &&
	                      (memory->trained_at < 0 || facts->game_seconds - memory->trained_at >= LF_BRAIN_TRAIN_COOLDOWN) &&
	                      (facts->train_skill >= 0 || facts->loan == 0 || facts->loot_value >= LF_BRAIN_LOOT_TO_SELL);

	/* the work runs, but a lesson is due (the level follows the skills
	 * far faster than the work's fights): the lesson first, then the work */
	/* (a run given up is not waited out: new work, its pay sooner; a
	 * run stalled on a Harpy no swing hurt 23 times while the gold for
	 * Levitate waited on it, and Princess Morgiah's chapter ran out of
	 * its days) */
	/* (... unless nobody had work today: the run's waits again, not the
	 * asking: a run asked 190 times in a row and stalled 35 days) */
	if (work != NULL && facts->goal_status == 1 && !lesson_due &&
	    (!work_given_up(facts, memory, LF_BRAIN_STALLS_ABANDON_WORK) || memory->work_failed_day == facts->day)) {
		play_quest(facts, work, memory, LF_BRAIN_STALLS_ABANDON_WORK, action);
		return "level-quest";
	}
	if (sell_loot(facts, memory, facts->member && facts->train_price > 0 && facts->gold < facts->train_price,
	              "lessons", action))
		return "sell";
	if (borrow_gold(facts, memory, facts->member && facts->train_price > 0 && facts->gold < facts->train_price &&
	                (facts->loot_value < LF_BRAIN_LOOT_TO_SELL || memory->sold_day == facts->day), action))
		return "borrow";
	return guild_stages(facts, &level_guild, memory, action);
}

/* a quest of the log waits for a level the player has not reached
 * ("Reach level 3": S0000999 opens the story's chapters by level) */
static gboolean
waits_for_level(const LfBrainFacts *facts)
{
	guint i;
	guint j;

	for (i = 0; i < facts->n_quests; i++)
		for (j = 0; j < facts->quests[i].n_objs; j++)
			if (facts->quests[i].objs[j].kind == LF_QUEST_OBJECTIVE_CLEAR_LEVEL &&
			    facts->quests[i].objs[j].total > facts->level)
				return TRUE;
	return FALSE;
}

/* the goal's run given up (its objective stalled on @abandon times:
 * LF_BRAIN_STALLS_ABANDON for a guild's goal, LF_BRAIN_STALLS_ABANDON_WORK
 * for the level work of the story's goals; a wereboar no walk reaches); it
 * no longer holds the story back while its clock runs out */
static gboolean
work_given_up(
	const LfBrainFacts  *facts,
	const LfBrainMemory *memory,
	guint                abandon
){
	const LfBrainQuest *work = facts->goal_uid != 0 ? quest_by_uid(facts, facts->goal_uid) : NULL;
	g_autofree gchar *key = NULL;

	if (work == NULL || work->objective == NULL)
		return FALSE;
	key = g_strdup_printf("stall:%s", work->objective);
	return GPOINTER_TO_UINT(g_hash_table_lookup(memory->bare_tries, key)) >= abandon;
}

/* whether the log knows where any of @quest's objectives is */
static gboolean
any_sited(const LfBrainQuest *quest)
{
	guint j;

	for (j = 0; j < quest->n_objs; j++)
		if (quest->objs[j].sited)
			return TRUE;
	return FALSE;
}

/* a chapter of the story (S0000xxx but S0000999's list of the courts) */
static gboolean
is_chapter(const LfBrainQuest *quest)
{
	return quest != NULL && g_str_has_prefix(quest->quest, "S0000") && g_strcmp0(quest->quest, "S0000999") != 0;
}

/* a chapter whose objective has not been tried LF_BRAIN_OBJECTIVE_TRIES
 * times: its clock runs, it is played before any level work */
/* a chapter with an objective, not waiting for a level ("Queen Akorithi
 * awaits": its deliveries listed ahead of "Reach level 7" are not played
 * before it, its people turn the player away until then) */
/* the objective of @quest stalled on at this level (time let pass for
 * it twice): a wait clears its tries, its stalls stay (S0000999's court
 * of Prince Lhotun, the only one left, met and waited for 600 times at
 * level 8, the level work never taken); a level on, it is tried again
 * (a court's chapter opens by level: Nulfaga's waited for level 9) */
static gboolean
objective_stalled(
	const LfBrainFacts  *facts,
	const LfBrainQuest  *quest,
	const LfBrainMemory *memory
){
	g_autofree gchar *key = NULL;

	if (quest == NULL || memory == NULL || quest->objective == NULL)
		return FALSE;
	key = g_strdup_printf("stall@%d:%s", facts->level, quest->objective);
	return GPOINTER_TO_UINT(g_hash_table_lookup(memory->bare_tries, key)) >= LF_BRAIN_STALLS_SWITCH;
}

/* a chapter's foe it stalled on (the fights ran out, time passed for
 * it twice) below level 9: the levels first (a run fought the Lich of
 * the King of Worms' chapter at level 7, 545 times) */
static gboolean
foe_out_of_level(
	const LfBrainFacts  *facts,
	const LfBrainQuest  *quest,
	const LfBrainMemory *memory
){
	g_autofree gchar *key = NULL;

	if (quest == NULL || memory == NULL || quest->kind != LF_QUEST_OBJECTIVE_DEFEAT || quest->objective == NULL ||
	    facts->level >= 9)
		return FALSE;
	key = g_strdup_printf("stall:%s", quest->objective);
	return GPOINTER_TO_UINT(g_hash_table_lookup(memory->bare_tries, key)) >= LF_BRAIN_STALLS_SWITCH;
}

/* a chapter of the story whose foe was stalled on (its DEFEAT
 * objective, time let pass for it twice), at any level */
static gboolean
chapter_foe_stalled(
	const LfBrainFacts  *facts,
	const LfBrainMemory *memory
){
	guint i;

	for (i = 0; i < facts->n_quests; i++) {
		const LfBrainQuest *quest = &facts->quests[i];
		g_autofree gchar *key = NULL;

		if (!is_chapter(quest) || quest->kind != LF_QUEST_OBJECTIVE_DEFEAT || quest->objective == NULL)
			continue;
		key = g_strdup_printf("stall:%s", quest->objective);
		if (GPOINTER_TO_UINT(g_hash_table_lookup(memory->bare_tries, key)) >= LF_BRAIN_STALLS_SWITCH)
			return TRUE;
	}
	return FALSE;
}

static gboolean
open_chapter(
	const LfBrainFacts  *facts,
	const LfBrainQuest  *quest,
	const LfBrainMemory *memory
){
	guint j;

	if (!is_chapter(quest) || !quest->has_objective)
		return FALSE;
	if (foe_out_of_level(facts, quest, memory))
		return FALSE;
	/* a delivery whose item is not in the pack, the only step with a site,
	 * stalled on twice at this level: its person waits for more than the
	 * walk (Gortwog's chapter: Medora is mute until its 30 days, her
	 * regard and level 10, and the Lich dust comes from a mummy later;
	 * a run walked down Direnni Tower to her and Recalled out 13 times):
	 * the level work, its waits letting the chapter's clocks run */
	if (quest->kind == LF_QUEST_OBJECTIVE_DELIVER && !quest->carried && !quest->holds_item &&
	    objective_stalled(facts, quest, memory))
		return FALSE;
	/* an item of its deliveries in the pack: the delivery is played now,
	 * whatever level a later step waits for (Helseth's courier lists a
	 * level beyond the parchment, and the run went to the guild with it) */
	/* ... unless the delivery itself stalled at this level while a level
	 * step waits: its person waits for the level too (Gortwog's chapter:
	 * Medora takes the Lich dust at level 10, and a run at level 9 carried
	 * it down Direnni Tower and Recalled out again and again) */
	for (j = 0; j < quest->n_objs; j++)
		if (quest->objs[j].kind == LF_QUEST_OBJECTIVE_CLEAR_LEVEL && quest->objs[j].total > facts->level)
			return (quest->holds_item || quest->carried) && !objective_stalled(facts, quest, memory);
	return TRUE;
}

static gboolean
fresh_chapter(
	const LfBrainFacts  *facts,
	const LfBrainQuest  *quest,
	const LfBrainMemory *memory
){
	/* its delivery's item in the pack counts as fresh too (Helseth's
	 * parchment waited in the pack while a guild run went on, the tries
	 * spent on meeting him "tomorrow" still counted) */
	return open_chapter(facts, quest, memory) &&
	       (quest->carried || quest->holds_item ||
	        lf_brain_memory_tries(memory, quest->uid, quest->task, quest->kind) < LF_BRAIN_OBJECTIVE_TRIES);
}

/* the goal's run (the guild's work, the initiation, the letter's quest) */
static const LfBrainQuest *
goal_quest(
	const LfBrainFacts  *facts,
	const LfBrainGoal   *goal,
	const LfBrainMemory *memory
){
	const LfBrainQuest *quest;
	guint i;

	/* the story's goals: a chapter with a fresh objective before the
	 * level work's run (S0000002, Helseth's courier: the parchment waited
	 * while the guild's run went on, until the chapter's clock ran out) */
	if (goal->kind == LF_BRAIN_GOAL_MAINQUEST || goal->kind == LF_BRAIN_GOAL_ENDING) {
		for (i = facts->n_quests; i > 0; i--)
			if (fresh_chapter(facts, &facts->quests[i - 1], memory))
				return &facts->quests[i - 1];
	}
	/* (on the story's goals not a level work's run given up: an open
	 * chapter goes on while its clock runs out) */
	if (facts->goal_uid != 0 &&
	    !((goal->kind == LF_BRAIN_GOAL_MAINQUEST || goal->kind == LF_BRAIN_GOAL_ENDING) &&
	      work_given_up(facts, memory, LF_BRAIN_STALLS_ABANDON_WORK))) {
		quest = quest_by_uid(facts, facts->goal_uid);
		if (quest != NULL)
			return quest;
	}
	switch (goal->kind) {
	case LF_BRAIN_GOAL_OPENING:
		return quest_by_name(facts, "_BRISIEN");
	case LF_BRAIN_GOAL_MAINQUEST:
	case LF_BRAIN_GOAL_ENDING:
		/* a chapter of the story running (S0000001, the missing prince,
		 * after Lhotun's audience) before S0000999's list of the courts
		 * to visit, the newest first: the brain met Lhotun again and
		 * again while the chapter he gave waited */
		for (i = facts->n_quests; i > 0; i--) {
			const LfBrainQuest *chapter = &facts->quests[i - 1];

			if (chapter->has_objective && is_chapter(chapter))
				return chapter;
		}
		/* fall through */
	case LF_BRAIN_GOAL_DAEDRA:
	case LF_BRAIN_GOAL_PLAY:
		/* the focus, else the first run of the log with an objective
		 * (a focus with nothing to do is passed over: S0000015, its diary
		 * given, waits on two other chapters' globals, and the story
		 * waited on it while S0000999's courts gave none) */
		if (facts->focus != 0 && (quest = quest_by_uid(facts, facts->focus)) != NULL &&
		    (quest->has_objective || goal->kind == LF_BRAIN_GOAL_DAEDRA || goal->kind == LF_BRAIN_GOAL_PLAY))
			return quest;
		for (i = 0; i < facts->n_quests; i++)
			if (facts->quests[i].has_objective)
				return &facts->quests[i];
		return NULL;
	case LF_BRAIN_GOAL_GUILD:
	default:
		return NULL;
	}
}

const gchar *
lf_brain_decide(
	const LfBrainFacts     *facts,
	const LfBrainJudgments *judgments,
	const LfBrainGoal      *goal,
	const LfBrainMemory    *memory,
	LfBrainAction          *action
){
	const LfBrainQuest *quest;

	lf_brain_action_clear(action);

	/* --- the character and the world --- */
	if (facts->chargen) {
		if (judgments->chargen_class == NULL) {
			decide(action, LF_BRAIN_ACTION_NONE, NULL, NULL, 0, "the class for the goal: asked");
			return "character";
		}
		decide(action, LF_BRAIN_ACTION_CHARGEN, judgments->chargen_class, NULL, 0,
		       "a %s for '%s'", judgments->chargen_class, goal->text);
		return "character";
	}
	if (!facts->have_world) {
		decide(action, LF_BRAIN_ACTION_NONE, NULL, NULL, 0, "no world yet");
		return "start";
	}
	/* a Recall cast waits for its choice (DFU's Teleport window): the
	 * one it was cast for; back to an anchor that is gone, none */
	if (facts->teleport_choice) {
		gint choice = memory->recall_intent == 1 && !facts->anchored ? -1 : memory->recall_intent;

		decide(action, LF_BRAIN_ACTION_CHOOSE, NULL, NULL, choice, "%s", choice == 1 ? "Recall: back to the anchor" :
		       choice == 0 ? "Recall: the anchor here" : "Recall: no anchor to go back to");
		return "recall";
	}

	/* --- the goal reached (checked before anything else is started) --- */
	switch (goal->kind) {
	case LF_BRAIN_GOAL_OPENING:
	case LF_BRAIN_GOAL_GUILD:
	case LF_BRAIN_GOAL_DAEDRA:
		/* a guild joined at its hall: the run succeeded and paid in
		 * standing (cert.guild_steps()'s "paid"); a run that paid only in
		 * gold is followed by more work */
		if (facts->goal_status == 2 && (goal->kind != LF_BRAIN_GOAL_GUILD || facts->member) &&
		    (goal->kind != LF_BRAIN_GOAL_GUILD || lf_brain_goal_by_initiation(goal) ||
		     memory->work_reputation == G_MININT || facts->reputation > memory->work_reputation)) {
			decide(action, LF_BRAIN_ACTION_DONE, NULL, NULL, 0, "'%s' reached", goal->text);
			return "done";
		}
		break;
	case LF_BRAIN_GOAL_MAINQUEST:
	case LF_BRAIN_GOAL_ENDING:
		if (facts->game_completed) {
			if (goal->kind == LF_BRAIN_GOAL_ENDING && facts->ending != NULL &&
			    g_ascii_strcasecmp(facts->ending, goal->name) != 0) {
				decide(action, LF_BRAIN_ACTION_FAIL, NULL, NULL, 0, "the game ended with %s, not %s",
				       facts->ending, goal->name);
				return "done";
			}
			decide(action, LF_BRAIN_ACTION_DONE, NULL, NULL, 0, "the game is completed (%s)",
			       facts->ending != NULL && *facts->ending != '\0' ? facts->ending : "an ending");
			return "done";
		}
		break;
	case LF_BRAIN_GOAL_PLAY:
	default:
		break;
	}

	/* --- a vampire's trip by day: the sun burns, the night is waited
	 * for (forty refusals by day failed a run; at 17 the brain's night
	 * has begun, but not the dusk: the trip was refused again and
	 * again until 18) --- */
	if (memory->same_failures > 0 && memory->last_failed != NULL &&
	    strstr(memory->last_failed, "burned by the sun") != NULL && (!facts->night || facts->sun_burns)) {
		wait_for(facts, memory, 20, "a vampire travels by night: the dusk", action);
		return "night-trip";
	}

	/* --- a flight refused for want of spell points (Levitate cast with
	 * 26 of 75: a run in Direnni Tower failed "cannot fly" 42 times):
	 * time passes, a rest gives the magicka back --- */
	if (memory->same_failures > 0 && memory->last_failed != NULL &&
	    strstr(memory->last_failed, "cannot fly") != NULL && facts->magicka < 0.95 &&
	    memory->same_failures < LF_BRAIN_MAX_SAME_FAILURES) {
		wait_for(facts, memory, (facts->hour + 4) % 24, "no spell points to fly: a rest for the magicka", action);
		return "magicka";
	}

	/* --- an exit walk with no path (or one that ran out of time) from
	 * where the exit cannot be walked to (Medora's chamber of Direnni
	 * Tower: ten walks of a minute and more each before the trap was
	 * seen), Recall's anchor set: back to it at once --- */
	if (facts->space == LF_SPACE_DUNGEON && facts->has_recall && facts->anchored && !facts->silenced &&
	    facts->exit_checked && !facts->exit_walkable && memory->same_failures > 0 && memory->last_failed != NULL &&
	    (strstr(memory->last_failed, "exit: no path") != NULL ||
	     strstr(memory->last_failed, "exit: timed out") != NULL) &&
	    (facts->magicka_points >= facts->recall_cost || facts->god_mode)) {
		decide(action, LF_BRAIN_ACTION_RECALL, facts->recall_spell, NULL, 1,
		       "no path to the exit from here: Recall to the anchor");
		return "trapped";
	}

	/* --- trips refused for foes the fights do not beat (a wraith and a
	 * ghost that shadowed a level 2 run through the wilderness: 50
	 * refusals, every walk to the waypoint timed out), Recall's anchor
	 * set elsewhere: back to it, out of their reach --- */
	if (facts->space == LF_SPACE_EXTERIOR && facts->has_recall && facts->anchored && !facts->silenced &&
	    memory->trips_blocked >= LF_BRAIN_TRIPS_BLOCKED_RECALL && memory->anchor_location != NULL &&
	    g_strcmp0(memory->anchor_location, facts->location != NULL ? facts->location : "") != 0 &&
	    (facts->magicka_points >= facts->recall_cost || facts->god_mode)) {
		decide(action, LF_BRAIN_ACTION_RECALL, facts->recall_spell, NULL, 1,
		       "%u trips refused for foes about: Recall to the anchor at %s", memory->trips_blocked,
		       memory->anchor_location);
		return "trapped";
	}

	/* --- stuck on one failure --- */
	if (memory->same_failures >= LF_BRAIN_MAX_SAME_FAILURES) {
		decide(action, LF_BRAIN_ACTION_FAIL, NULL, NULL, 0, "stuck: %s (%u times)", memory->last_failed,
		       memory->same_failures);
		return "stuck";
	}
	/* left where the exit cannot be walked to (a fight's chase down a
	 * pit): the save made at the door, as a player would load one */
	/* (in a dungeon a walk that ends stuck as well: a pit whose only way
	 * out is a climb the player keeps falling from; the stage's save lay
	 * in the pit, six reloads of it went nowhere) */
	if (facts->space != LF_SPACE_EXTERIOR && memory->fail_streak >= LF_BRAIN_TRAPPED &&
	    (strstr(memory->last_failed, "no path") != NULL ||
	     (facts->space == LF_SPACE_DUNGEON && strstr(memory->last_failed, "stuck") != NULL) ||
	     /* (an exit walk that times out again and again, in a dungeon or a
	      * building: Evelyrrya Cultus held a run 92 tries, a building 36) */
	     strstr(memory->last_failed, "exit: timed out") != NULL ||
	     /* (... or ends stuck: a tavern in Daggerfall held a run whose
	      * walled-in trips each spent 25 days, until day 167838) */
	     strstr(memory->last_failed, "exit: stuck") != NULL) &&
	    memory->reloads < 8) {
		/* the save at the door loaded twice and the trap still holds (it
		 * was made inside the trap: Direnni Tower's entry save lay in
		 * Medora's chamber, whose way out the walker does not find): the
		 * stage's save, made before */
		/* Recall's anchor set at the door: back to it, as a player
		 * would leave Medora's chamber; short of spell points, a rest
		 * for them first */
		if (facts->has_recall && facts->anchored) {
			/* (silenced, a beast under the full moon: the hours pass;
			 * a run's anchor cast was refused 36 times in a row) */
			if (facts->silenced) {
				wait_for(facts, memory, (facts->hour + 2) % 24, "no way out, and silenced: time passes for Recall",
				         action);
				return "magicka";
			}
			if (facts->magicka_points >= facts->recall_cost || facts->god_mode) {
				decide(action, LF_BRAIN_ACTION_RECALL, facts->recall_spell, NULL, 1,
				       "no way out (%u failures): Recall to the anchor", memory->fail_streak);
				return "trapped";
			}
			wait_for(facts, memory, (facts->hour + 4) % 24, "no way out: a rest for Recall's spell points", action);
			return "magicka";
		}
		if (memory->entry_traps >= 2) {
			decide(action, LF_BRAIN_ACTION_RELOAD, NULL, NULL, 0,
			       "no way out (%u failures), the save at the door trapped too: the last stage's save",
			       memory->fail_streak);
			return "trapped";
		}
		decide(action, LF_BRAIN_ACTION_RELOAD, "brain-entry", NULL, 0, "no way out (%u failures): the save at the door",
		       memory->fail_streak);
		return "trapped";
	}
	/* in a dungeon the story's work lies in, Recall's anchor where the
	 * exit is still walked to (the door), before the way drops into a
	 * room with no walk back; or outside it, before going in (a walk
	 * to the waypoint goes in and on to Medora in one: the brain never
	 * stood at the door, and the save at a door in Daggerfall sent the
	 * run back there after every trap) */
	if (((facts->space == LF_SPACE_DUNGEON && facts->exit_walkable) ||
	     /* (no tavern: a town's streets have one, a dungeon's few
	      * houses none; Direnni Tower's count as a town's buildings) */
	     (facts->space == LF_SPACE_EXTERIOR && !facts->has_tavern)) &&
	    facts->has_recall && !facts->silenced && facts->n_foes == 0 &&
	    /* (a named place: the wilderness has no name, and an anchor
	     * there held a run among the foes it should leave) */
	    facts->location != NULL && *facts->location != '\0' && work_in(facts, facts->location) &&
	    (!facts->anchored || g_strcmp0(memory->anchor_location, facts->location) != 0) &&
	    (facts->magicka_points >= facts->recall_cost || facts->god_mode)) {
		decide(action, LF_BRAIN_ACTION_RECALL, facts->recall_spell, NULL, 0, "Recall's anchor at the door of %s",
		       facts->location);
		return "anchor";
	}
	/* in a town's streets, the walks ending stuck or with no path (a
	 * closed yard behind The Feather and Goat in Daggerfall, where its
	 * exit leaves a player who went in from the yard; its low wall is no
	 * way the walker finds): a trip to the town itself, as a player would
	 * take one, sets the player down at its gate */
	if (facts->n_foes == 0 &&
	    ((facts->space == LF_SPACE_EXTERIOR && facts->in_town) || facts->in_tavern) && facts->location != NULL &&
	    *facts->location != '\0' && memory->street_stuck >= LF_BRAIN_STREET_STUCK) {
		/* by night the streets' ghosts refuse the trip: the morning first,
		 * in the tavern */
		/* (never a vampire's: its trips go by night, and the morning and
		 * the dusk were waited for in turn, nine game days in a row) */
		if (facts->night && facts->in_tavern && !facts->vampire) {
			decide(action, LF_BRAIN_ACTION_WAIT, NULL, NULL, 8, "walled in by night: the morning, for a trip to the gate");
			return "walled-in";
		}
		if (facts->night && !facts->vampire) {
			wait_for(facts, memory, 8, "walled in by night: the morning, for a trip to the gate", action);
			return "walled-in";
		}
		/* a vampire by day: the sun refuses the trip, the dusk is waited
		 * for where the player is (the walled-in and the night-trip took
		 * turns, a trip and a tavern, until the exits stuck 40 times) */
		if (facts->sun_burns) {
			decide(action, LF_BRAIN_ACTION_WAIT, NULL, NULL, 20, "walled in by day, a vampire: the dusk, for a trip to the gate");
			return "walled-in";
		}
		/* the trip refused for foes about, out of the fight's reach: time
		 * passes before the next try (forty refusals failed a run) */
		if (memory->same_failures >= 3 && strstr(memory->last_failed, "enemies nearby") != NULL) {
			wait_for(facts, memory, (facts->hour + 3) % 24, "walled in, the trip refused for foes about: time passes",
			         action);
			return "walled-in";
		}
		decide(action, LF_BRAIN_ACTION_TRAVEL, facts->location, facts->region, 0,
		       "walled in (%u walks stuck): a trip to %s's gate", memory->street_stuck, facts->location);
		return "walled-in";
	}
	/* nothing went through for long, the waits between did not help (a
	 * foe wedged against the player, a corner the walker cannot leave):
	 * the save of the last stage, as a player would load it */
	if (memory->fail_streak >= LF_BRAIN_FAIL_STREAK_RELOAD && memory->reloads < 8) {
		decide(action, LF_BRAIN_ACTION_RELOAD, NULL, NULL, 0, "%u failures in a row: the last save", memory->fail_streak);
		return "wedged";
	}
	/* failures taking turns, nothing going through: time passes (the
	 * foes about may go, the passers-by come back) */
	if (memory->fail_streak >= LF_BRAIN_FAIL_STREAK_WAIT && memory->fail_streak % LF_BRAIN_FAIL_STREAK_WAIT == 0 &&
	    memory->streak_waited != memory->fail_streak) {
		decide(action, LF_BRAIN_ACTION_WAIT, NULL, NULL, (facts->hour + 2) % 24,
		       "%u failures in a row: time passes", memory->fail_streak);
		return "wait";
	}
	/* walks outside that keep ending stuck (a corner of the streets, a
	 * fence the planner does not see): a trip into the town it is in puts
	 * the player at its arrival, as a player would */
	if (memory->same_failures >= LF_BRAIN_UNSTICK_AFTER && memory->same_failures % LF_BRAIN_UNSTICK_AFTER == 0 &&
	    strstr(memory->last_failed, "stuck") != NULL && facts->space == LF_SPACE_EXTERIOR &&
	    facts->n_foes == 0 && facts->location != NULL && *facts->location != '\0') {
		decide(action, LF_BRAIN_ACTION_TRAVEL, facts->location, facts->region, 0,
		       "stuck %u times: a trip back into %s", memory->same_failures, facts->location);
		return "unstick";
	}

	/* --- the shared rows --- */
	if (facts->dead) {
		if (memory->reloads >= 8) {
			decide(action, LF_BRAIN_ACTION_FAIL, NULL, NULL, 0, "died %u times", memory->reloads);
			return "death";
		}
		decide(action, LF_BRAIN_ACTION_RELOAD, NULL, NULL, 0, "dead: the last save");
		return "death";
	}
	if (facts->prompt) {
		if (judgments->prompt_id != facts->prompt_id || judgments->prompt_yes < 0.0) {
			decide(action, LF_BRAIN_ACTION_NONE, NULL, NULL, 0, "the prompt of %s: asked", facts->prompt_quest);
			return "prompt";
		}
		decide(action, LF_BRAIN_ACTION_ANSWER, facts->prompt_quest, NULL, judgments->prompt_yes >= 0.5 ? 0 : 1,
		       "%s: %s (%.2f)", facts->prompt_quest, judgments->prompt_yes >= 0.5 ? "yes" : "no",
		       judgments->prompt_yes);
		return "prompt";
	}
	/* the law: a guard's "do you surrender?" (the guards of a pursuit
	 * refuse every trip; the court ends it), then the court's plea */
	if (facts->court) {
		decide(action, LF_BRAIN_ACTION_COURT, NULL, NULL, LF_COURT_PLEA_GUILTY,
		       "in court: guilty, the lighter sentence");
		return "court";
	}
	if (facts->surrender) {
		decide(action, LF_BRAIN_ACTION_SURRENDER, NULL, NULL, 1, "the guards: surrender, the court ends the pursuit");
		return "court";
	}
	/* pursued in the streets: the guards come; standing lets them ask
	 * (running only makes them refuse every trip) */
	/* (in a region whose standing sends the watch, the pursuit is a
	 * criminal conspiracy and a court is days of a quest's clock: r196's
	 * Dark Brotherhood initiations were lost to sentences of 12 and 16
	 * days; out of the town at once, which ends it) */
	/* (nor for a guild that finds criminals: its crimes are the goal,
	 * and a court's sentence for murder was 226 days, past the
	 * initiation's 30) */
	if (facts->pursued && facts->space == LF_SPACE_EXTERIOR && facts->in_town &&
	    facts->legal_rep >= LF_BRAIN_LEGAL_WATCHED && !lf_brain_goal_by_initiation(goal) &&
	    memory->pursuit_stands < LF_BRAIN_PURSUIT_STANDS) {
		decide(action, LF_BRAIN_ACTION_WAIT, "stand", NULL, 0, "the guards pursue: they are let come");
		return "court";
	}
	/* ... the guards never came: out of the town's area on foot, which
	 * ends the pursuit (DFU OnExitLocationRect; a trip is refused while
	 * it lasts).  A run stood for guards in Wayrest's streets for days,
	 * its Prince giving no answer to a wanted man */
	if (facts->pursued && facts->space == LF_SPACE_EXTERIOR && facts->in_town) {
		decide(action, LF_BRAIN_ACTION_WAIT, "out-of-town", NULL, (gint64)(memory->out_of_town % 4),
		       "the guards pursue and do not come: out of the town, which ends the pursuit");
		return "court";
	}
	/* a question waiting for a typed answer (a guard's terms, a riddle) */
	if (facts->question[0] != '\0') {
		if (judgments->answer == NULL || g_strcmp0(judgments->answer_for, facts->question) != 0) {
			decide(action, LF_BRAIN_ACTION_NONE, NULL, NULL, 0, "the answer to the question: asked");
			return "question";
		}
		decide(action, LF_BRAIN_ACTION_REPLY, judgments->answer, NULL, 0, "answered '%s'", judgments->answer);
		return "question";
	}
	/* a lycanthrope in beast form: back to the human form first, nobody
	 * answers the beast ("You get no response": a run met a queen who
	 * turned it away for days, a werewolf by day) */
	if (facts->beast_form && !facts->full_moon) {
		decide(action, LF_BRAIN_ACTION_HUMAN_FORM, NULL, NULL, 0, "back to the human form");
		return "human-form";
	}
	/* empty hands and a weapon in the pack (a new character): in hand */
	if (facts->pack_weapon != 0) {
		decide(action, LF_BRAIN_ACTION_EQUIP, NULL, NULL, facts->pack_weapon, "a weapon from the pack in hand");
		return "fight";
	}
	/* a foe blades do not touch: the spell the model named, else left alone */
	if (facts->n_foes > 0 && facts->foes[0].immune) {
		const LfBrainFoe *foe = &facts->foes[0];
		guint i;

		if (judgments->spell_foe == NULL || g_strcmp0(judgments->spell_foe, foe->name) != 0) {
			decide(action, LF_BRAIN_ACTION_NONE, NULL, NULL, 0, "a spell for %s: asked", foe->name);
			return "fight";
		}
		for (i = 0; judgments->spell != NULL && *judgments->spell != '\0' && i < facts->n_spells; i++) {
			if (g_strcmp0(facts->spells[i].name, judgments->spell) != 0)
				continue;
			/* (god mode casts whatever the magicka: lf-effect-manager.c;
			 * a run's one Shock at Hircine's wereboar left it to fists) */
			if (facts->spells[i].cost <= facts->magicka_points || facts->god_mode) {
				decide(action, LF_BRAIN_ACTION_CAST, judgments->spell, NULL, foe->id, "%s at %s (%.0f m)",
				       judgments->spell, foe->name, (gdouble)foe->distance);
				return "fight";
			}
		}
		/* no spell or no magicka: fists (weapons need a metal it does not
		 * fear, hands need none), a few times; then it is left alone */
		{
			g_autofree gchar *key = g_strdup_printf("%" G_GUINT64_FORMAT, (guint64)foe->id);
			guint tries = GPOINTER_TO_UINT(g_hash_table_lookup(memory->bare_tries, key));

			if (tries < LF_BRAIN_BARE_TRIES) {
				decide(action, LF_BRAIN_ACTION_BARE, foe->name, NULL, foe->id,
				       "weapons do not hurt %s: fists (%u)", foe->name, tries + 1);
				return "fight";
			}
		}
	} else if (facts->n_foes > 0) {
		if (!facts->god_mode && judgments->flee >= LF_BRAIN_YES && facts->space != LF_SPACE_EXTERIOR) {
			decide(action, LF_BRAIN_ACTION_FLEE, facts->foes[0].name, NULL, 0, "%s is too much (%.2f)",
			       facts->foes[0].name, judgments->flee);
			return "fight";
		}
		decide(action, LF_BRAIN_ACTION_FIGHT, facts->foes[0].name, NULL, 0, "%s at %.0f m%s",
		       facts->foes[0].name, (gdouble)facts->foes[0].distance,
		       facts->n_foes > 1 ? " and others" : "");
		return "fight";
	}
	if (memory->stowed != 0 && (facts->n_foes == 0 || !facts->foes[0].immune)) {
		decide(action, LF_BRAIN_ACTION_EQUIP, NULL, NULL, (gint64)memory->stowed, "the weapon back in hand");
		return "fight";
	}
	/* (not past LF_BRAIN_LOOT_LOAD: the pack full, the loot is left) */
	if (facts->n_loot > 0 && memory->fought && memory->loots < 2 && facts->encumbrance < LF_BRAIN_LOOT_LOAD) {
		decide(action, LF_BRAIN_ACTION_LOOT, NULL, NULL, 0, "%u bodies or piles near", facts->n_loot);
		return "loot";
	}
	if (!facts->god_mode && facts->health < 0.4) {
		decide(action, LF_BRAIN_ACTION_REST, NULL, NULL, 0, "health %.0f%%", facts->health * 100.0);
		return "rest";
	}
	if (facts->n_unread > 0) {
		decide(action, LF_BRAIN_ACTION_READ, NULL, NULL, facts->unread[0], "a letter to read");
		return "read";
	}

	/* --- a walk inside failed: the lever, switch or guard near that opens
	 * the way (an action chain ending at a locked door) --- */
	if (memory->seek_unlock && facts->unlocker != 0) {
		decide(action, LF_BRAIN_ACTION_UNLOCK, NULL, NULL, facts->unlocker, "what opens the locked door near");
		return "unlock";
	}

	/* --- M24: in a dungeon of a quest waiting on a global variable, the
	 * object that sets it (Lysandus' coffin, global 43, the powder used
	 * on it: S0000022's "find his tomb and use it") --- */
	if (facts->global_setter != 0) {
		decide(action, LF_BRAIN_ACTION_USE, NULL, NULL, facts->global_setter, "what the quest waits on here");
		return "use";
	}

	/* --- waits that never end (foes about for good, news that never
	 * comes): the goal is stalled --- */
	if (memory->idle_waits >= LF_BRAIN_MAX_IDLE_WAITS ||
	    (memory->idle_since >= 0 && facts->game_seconds - memory->idle_since > LF_BRAIN_MAX_IDLE_SECONDS)) {
		decide(action, LF_BRAIN_ACTION_FAIL, NULL, NULL, 0, "%u waits, %" G_GINT64_FORMAT " game days, with nothing to do",
		       memory->idle_waits, memory->idle_since >= 0 ? (facts->game_seconds - memory->idle_since) / 86400 : 0);
		return "stalled";
	}

	/* --- foes about refused a rest or a trip: indoors until they go --- */
	if (memory->rest_refused && facts->in_town && facts->has_tavern && facts->space == LF_SPACE_EXTERIOR &&
	    memory->door_fails < LF_BRAIN_DOOR_FAILS) {
		decide(action, LF_BRAIN_ACTION_ENTER, "@tavern", NULL, 0, "foes about refuse a rest or a trip: indoors");
		return "foes-about";
	}
	if (memory->rest_refused && facts->in_tavern) {
		decide(action, LF_BRAIN_ACTION_WAIT, NULL, NULL, facts->night ? 7 : MIN(facts->hour + 3, 23),
		       "foes about outside: a while in the tavern");
		return "foes-about";
	}

	/* --- a disease carried (a werebeast's bite): a temple's cure; the
	 * story's goals only (a guild's or a Prince's run keeps its clock) --- */
	if ((goal->kind == LF_BRAIN_GOAL_MAINQUEST || goal->kind == LF_BRAIN_GOAL_ENDING) &&
	    cure_stages(facts, memory, action))
		return "cure";

	/* --- a poison working (it drains attributes: Strength 0 carries
	 * nothing): Cure Poison cast on the player, bought first; the
	 * story's goals only (a guild's or a Prince's run keeps its clock) --- */
	if ((goal->kind == LF_BRAIN_GOAL_MAINQUEST || goal->kind == LF_BRAIN_GOAL_ENDING) && facts->poisons > 0 &&
	    !facts->silenced) {
		if (facts->has_cure_poison && (facts->magicka_points >= facts->cure_poison_cost || facts->god_mode)) {
			decide(action, LF_BRAIN_ACTION_CAST, facts->cure_poison_spell, NULL, 0, "%d poisons working: %s",
			       facts->poisons, facts->cure_poison_spell);
			return "cure-poison";
		}
		if (!facts->has_cure_poison && facts->cure_poison_price > 0 &&
		    (facts->cure_poison_cost <= facts->max_magicka_points || facts->god_mode) &&
		    spell_stages(facts, memory, "Cure-Poison", "Cure Poison", FALSE, facts->cure_poison_price, action))
			return "cure-poison";
	}

	/* --- a foe the weapon cannot hurt: one of a better material --- */
	if (weapon_stages(facts, memory, action))
		return "weapon";

	/* --- a trip refused for its price: the loot sold first --- */
	if (sell_loot(facts, memory, memory->need_gold, "the trip", action))
		return "sell";
	if (borrow_gold(facts, memory, memory->need_gold &&
	                (facts->loot_value < LF_BRAIN_LOOT_TO_SELL || memory->sold_day == facts->day), action))
		return "borrow";
	/* a purse the court's fines emptied: the loan before it is needed (a
	 * new character's purse is small too, and needs none) */
	if (borrow_gold(facts, memory, memory->sentenced > 0 && facts->gold < LF_BRAIN_GOLD_RESERVE, action))
		return "borrow";

	/* --- a full moon: the beast takes over every round (a run changed
	 * back hundreds of times in an hour); its fights go on, the rest
	 * waits for the moon to wane, nobody answers the beast --- */
	if (facts->beast_form && facts->full_moon) {
		wait_for(facts, memory, (facts->hour + 6) % 24, "a full moon: the beast's hours pass", action);
		return "full-moon";
	}

	/* --- the goal's own stages --- */
	quest = goal_quest(facts, goal, memory);
	switch (goal->kind) {
	case LF_BRAIN_GOAL_OPENING:
		return opening_stages(facts, goal, memory, quest, action);

	case LF_BRAIN_GOAL_GUILD:
		if (quest != NULL && facts->goal_status == 1) {
			play_quest(facts, quest, memory, LF_BRAIN_STALLS_ABANDON, action);
			return "quest";
		}
		if (lf_brain_goal_by_initiation(goal)) {
			if (facts->member) {
				decide(action, LF_BRAIN_ACTION_DONE, NULL, NULL, 0, "a member of %s", goal->name);
				return "done";
			}
			return initiation_stages(facts, judgments, goal, memory, action);
		}
		return guild_stages(facts, goal, memory, action);

	case LF_BRAIN_GOAL_DAEDRA:
		return daedra_stages(facts, goal, memory, quest, action);

	case LF_BRAIN_GOAL_MAINQUEST:
	case LF_BRAIN_GOAL_ENDING:
	case LF_BRAIN_GOAL_PLAY:
	default:
		/* the story begins with Brisienna */
		if (goal->kind != LF_BRAIN_GOAL_PLAY && quest_by_name(facts, "_BRISIEN") != NULL)
			return opening_stages(facts, goal, memory, quest_by_name(facts, "_BRISIEN"), action);
		/* Recall where a Mages Guild is at hand, before the level work
		 * takes the day (the runs that went to the guild's work first
		 * never came back to buy it below, and one died in a crypt's
		 * trap with 30 209 gold in the purse); a purse that keeps
		 * gold for the trips */
		if (goal->kind != LF_BRAIN_GOAL_PLAY && !facts->has_recall && facts->recall_price > 0 &&
		    facts->recall_cost <= facts->max_magicka_points && facts->gold >= facts->recall_price + LF_BRAIN_GOLD_RESERVE &&
		    (facts->in_mages_hall || (facts->has_mages_hall && facts->space != LF_SPACE_DUNGEON)) &&
		    spell_stages(facts, memory, "Teleport-Effect", "Recall", facts->has_recall, facts->recall_price, action))
			return "recall";
		/* a level the story waits for, or the level work running; and the
		 * story's people tried out below level 9 (its chapters open by
		 * level, S0000999, without saying so): work that levels first */
		/* an open chapter tried out is not sent to the level work (its
		 * stalls let time pass where the player is: Helseth's "meet me
		 * tomorrow" sent a run 60 days on foot to Daggerfall's guild and
		 * back, and the courier's clock ran out) */
		if (goal->kind != LF_BRAIN_GOAL_PLAY && !open_chapter(facts, quest, memory) &&
		    (waits_for_level(facts) || (facts->goal_uid != 0 && facts->goal_status == 1 && !work_given_up(facts, memory, LF_BRAIN_STALLS_ABANDON_WORK)) ||
		     (quest != NULL && quest->has_objective && facts->level < 9 &&
		      (lf_brain_memory_tries(memory, quest->uid, quest->task, quest->kind) >= LF_BRAIN_OBJECTIVE_TRIES ||
		       foe_out_of_level(facts, quest, memory))) ||
		     /* (at any level: a court met and waited for at level 9,
		      * 150 times Queen Aubk-i, the next level never sought) */
		     (quest != NULL && quest->has_objective && objective_stalled(facts, quest, memory)))) {
			const gchar *stage = level_stages(facts, memory, action);

			/* why a chapter waits (the journal's line for the tuning) */
			if (is_chapter(quest))
				g_message("brain: the level work before %s ('%s'): level wait %d, guild run %d, tried out %d",
				          quest->quest, quest->objective != NULL ? quest->objective : "", waits_for_level(facts),
				          facts->goal_uid != 0 && facts->goal_status == 1,
				          quest->has_objective && facts->level < 9 &&
				          lf_brain_memory_tries(memory, quest->uid, quest->task, quest->kind) >= LF_BRAIN_OBJECTIVE_TRIES);
			else {
				guint c;

				for (c = 0; c < facts->n_quests; c++)
					if (open_chapter(facts, &facts->quests[c], memory))
						g_message("brain: the level work before the open %s ('%s', item held %d, tried %u): "
						          "playing %s", facts->quests[c].quest, facts->quests[c].objective != NULL ?
						          facts->quests[c].objective : "", facts->quests[c].holds_item,
						          lf_brain_memory_tries(memory, facts->quests[c].uid, facts->quests[c].task,
						                                facts->quests[c].kind),
						          quest != NULL ? quest->quest : "no quest");
			}
			return stage;
		}
		/* out of the start's dungeon, unless a quest's work lies in it
		 * (S0000013, Aubk-i's parchment there: a run walked out of the
		 * Hold the moment it got in, until the chapter's clock ran out) */
		if (facts->location != NULL && g_strcmp0(facts->location, "Privateer's Hold") == 0 &&
		    facts->space != LF_SPACE_EXTERIOR && !work_in(facts, "Privateer's Hold")) {
			decide(action, LF_BRAIN_ACTION_LEAVE, NULL, NULL, 0, "out of Privateer's Hold");
			return "leave-the-hold";
		}
		/* a chapter's foe stalled on that the weapon in hand cannot hurt
		 * (the Lich of the King of Worms' chapter wants elven or better:
		 * a run with a silver claymore fought it 60 times at level 9,
		 * its purse short of the better weapon's shop): the gold first,
		 * the loot sold and a loan, then weapon_stages() buys it */
		if (goal->kind != LF_BRAIN_GOAL_PLAY && memory->need_metal > facts->weapon_material &&
		    chapter_foe_stalled(facts, memory) && facts->gold < LF_BRAIN_STORY_WEAPON_GOLD) {
			if (sell_loot(facts, memory, TRUE, "a weapon its foe feels", action))
				return "sell";
			if (borrow_gold(facts, memory, TRUE, action))
				return "borrow";
		}
		/* the Mantellan Crux (S0000016) is crossed with Levitate, and
		 * Shedungent's door (S0000005) lies high on Nulfaga's tower: the
		 * spell from a Mages Guild, by day, before either */
		/* ... and the purse short of its price: the gold first (the
		 * loot, a loan, else the guild's paid work); trips to the site
		 * without the spell only empty the purse (a run went to and fro
		 * between Daggerfall and Shedungent until it had nothing left) */
		if (goal->kind != LF_BRAIN_GOAL_PLAY && lf_brain_needs_levitate(facts) && !facts->has_levitate &&
		    facts->levitate_price > 0 && facts->gold < facts->levitate_price) {
			if (sell_loot(facts, memory, TRUE, "Levitate", action))
				return "sell";
			if (borrow_gold(facts, memory, TRUE, action))
				return "borrow";
			return level_stages(facts, memory, action);
		}
		if (goal->kind != LF_BRAIN_GOAL_PLAY && lf_brain_needs_levitate(facts) &&
		    spell_stages(facts, memory, "Levitate", "Levitate", facts->has_levitate, facts->levitate_price, action))
			return "levitate";
		/* Recall for a chapter whose room has no walk back (Medora's
		 * chamber), when the magicka holds its cost; short of its price
		 * the gold first, as for Levitate (a run without it was trapped
		 * in her chamber 1080 failures long, its reloads spent) */
		if (goal->kind != LF_BRAIN_GOAL_PLAY && lf_brain_needs_recall(facts) && !facts->has_recall &&
		    facts->recall_price > 0 && facts->recall_cost <= facts->max_magicka_points &&
		    facts->gold < facts->recall_price && facts->space != LF_SPACE_DUNGEON) {
			if (sell_loot(facts, memory, TRUE, "Recall", action))
				return "sell";
			if (borrow_gold(facts, memory, TRUE, action))
				return "borrow";
			return level_stages(facts, memory, action);
		}
		/* ... and wherever the story goes, once the purse pays: the way
		 * out of any dungeon's trap (a run trapped in a guild's dungeon,
		 * its reloads spent, 336 failures long) */
		if (goal->kind != LF_BRAIN_GOAL_PLAY && facts->recall_price > 0 &&
		    facts->recall_cost <= facts->max_magicka_points &&
		    spell_stages(facts, memory, "Teleport-Effect", "Recall", facts->has_recall, facts->recall_price, action))
			return "recall";
		if (quest != NULL) {
			/* the guidance's focus is the first tracked run with a sited
			 * objective: a run with none is never the focus, and is
			 * played as it is (S0000004 in Scourg Barrow: the King of
			 * Worms is the layout's own, not placed; the brain focused
			 * on it every tick, 200 000 times) */
			if (facts->focus != quest->uid && any_sited(quest)) {
				decide(action, LF_BRAIN_ACTION_FOCUS, quest->title, NULL, (gint64)quest->uid,
				       "follow %s", quest->title);
				return "quest";
			}
			play_quest(facts, quest, memory, LF_BRAIN_STALLS_ABANDON_WORK, action);
			return "quest";
		}
		if (get_to_town(facts, goal, action))
			return "travel";
		wait_for(facts, memory, (facts->hour + 6) % 24, "nothing in the log to do: time passes", action);
		return "wait";
	}
}
