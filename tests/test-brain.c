/*
 * test-brain.c - the brain's goals, its table and its replay (M24)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * No game and no model.  The goals parse ("guild:NAME@TOWN,REGION");
 * lf_brain_decide() is pure, so its rows are checked from hand-made
 * facts: a character to create, death, the prompt and its answer,
 * fights (and the flight the model may advise), loot after a fight,
 * wounds, letters, a guild's stages (the trip, the hall by day, joining,
 * the work), an initiation's crimes, the quest stage (the waypoint, the
 * objective's own action, the tries that let time pass), the opening's
 * news and the endings; the replay decider answers from a journal.
 */

#include <librefall.h>
#include <libregnum.h>

#include <glib/gstdio.h>
#include <string.h>

#include "brain/lf-brain-private.h"

/* =========================================================================
 * Fixture: facts, judgments, memory
 * ========================================================================= */

typedef struct {
	LfBrainFacts     facts;
	LfBrainJudgments judgments;
	LfBrainMemory    memory;
	LfBrainGoal      goal;
	LfBrainAction    action;
} Fx;

/* a character in Daggerfall's streets at noon, in good health */
static void
fx_setup(
	Fx            *f,
	gconstpointer  data
){
	(void)data;
	memset(&f->facts, 0, sizeof f->facts);
	memset(&f->judgments, 0, sizeof f->judgments);
	memset(&f->action, 0, sizeof f->action);
	lf_brain_judgments_clear(&f->judgments);
	lf_brain_memory_init(&f->memory);
	g_assert_true(lf_brain_goal_parse("play", &f->goal, NULL));
	f->facts.have_world = TRUE;
	f->facts.space = LF_SPACE_EXTERIOR;
	f->facts.location = g_strdup("Daggerfall");
	f->facts.region = g_strdup("Daggerfall");
	f->facts.in_town = TRUE;
	f->facts.has_tavern = TRUE;
	f->facts.hour = 12;
	f->facts.health = 1.0;
	f->facts.nearest_loot = -1.0f;
	f->facts.train_skill = -1;
	f->facts.pack_weapon = 0;
}

static void
fx_teardown(
	Fx            *f,
	gconstpointer  data
){
	(void)data;
	lf_brain_facts_clear(&f->facts);
	lf_brain_judgments_clear(&f->judgments);
	g_clear_pointer(&f->judgments.picks, g_hash_table_unref);
	lf_brain_memory_clear(&f->memory);
	lf_brain_goal_clear(&f->goal);
	lf_brain_action_clear(&f->action);
}

static void
set_goal(
	Fx          *f,
	const gchar *text
){
	lf_brain_goal_clear(&f->goal);
	g_assert_true(lf_brain_goal_parse(text, &f->goal, NULL));
}

/* one quest in the log with its first objective */
static LfBrainQuest *
add_quest(
	Fx                   *f,
	guint64               uid,
	const gchar          *name,
	LfQuestObjectiveKind  kind,
	LfQuestWaypointStep   step
){
	LfBrainQuest *quest = &f->facts.quests[f->facts.n_quests++];

	quest->uid = uid;
	quest->quest = g_strdup(name);
	quest->title = g_strdup(name);
	quest->journal = g_strdup("");
	quest->has_objective = TRUE;
	quest->kind = kind;
	quest->objective = g_strdup("Speak with someone");
	quest->target = g_strdup("Someone");
	quest->task = g_strdup("S.01");
	quest->step = step;
	quest->label = g_strdup("the waypoint");
	quest->distance = 10.0f;
	/* the log lists the objective, and knows where it is */
	quest->objs[0].kind = kind;
	quest->objs[0].sited = TRUE;
	quest->n_objs = 1;
	return quest;
}

static LfBrainActionKind
decide(Fx *f)
{
	(void)lf_brain_decide(&f->facts, &f->judgments, &f->goal, &f->memory, &f->action);
	return f->action.kind;
}

/* =========================================================================
 * Goals
 * ========================================================================= */

static void
test_goal_parse(void)
{
	g_autoptr(GError) error = NULL;
	LfBrainGoal goal;

	g_assert_true(lf_brain_goal_parse("guild:The Fighters Guild@Wayrest,Wayrest", &goal, NULL));
	g_assert_cmpint(goal.kind, ==, LF_BRAIN_GOAL_GUILD);
	g_assert_cmpstr(goal.name, ==, "The Fighters Guild");
	g_assert_cmpstr(lf_brain_goal_town(&goal), ==, "Wayrest");
	g_assert_cmpstr(lf_brain_goal_region(&goal), ==, "Wayrest");
	g_assert_false(lf_brain_goal_by_initiation(&goal));
	lf_brain_goal_clear(&goal);

	g_assert_true(lf_brain_goal_parse("guild:The Thieves Guild", &goal, NULL));
	g_assert_cmpstr(lf_brain_goal_town(&goal), ==, "Daggerfall");
	g_assert_true(lf_brain_goal_by_initiation(&goal));
	lf_brain_goal_clear(&goal);

	g_assert_true(lf_brain_goal_parse(NULL, &goal, NULL));
	g_assert_cmpint(goal.kind, ==, LF_BRAIN_GOAL_PLAY);
	lf_brain_goal_clear(&goal);

	g_assert_true(lf_brain_goal_parse("ending:blades", &goal, NULL));
	g_assert_cmpint(goal.kind, ==, LF_BRAIN_GOAL_ENDING);
	lf_brain_goal_clear(&goal);

	g_assert_false(lf_brain_goal_parse("guild", &goal, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_false(lf_brain_goal_parse("conquer", &goal, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
}

/* =========================================================================
 * The shared rows
 * ========================================================================= */

static void
test_character_first(
	Fx            *f,
	gconstpointer  data
){
	(void)data;
	f->facts.chargen = TRUE;
	/* the class is the model's: asked first */
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_NONE);
	f->judgments.chargen_class = g_strdup("Mage");
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_CHARGEN);
	g_assert_cmpstr(f->action.target, ==, "Mage");
}

static void
test_death_reloads(
	Fx            *f,
	gconstpointer  data
){
	(void)data;
	f->facts.dead = TRUE;
	f->facts.n_foes = 1;
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_RELOAD);
	f->memory.reloads = 8;
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_FAIL);
}

static void
test_prompt_answers(
	Fx            *f,
	gconstpointer  data
){
	(void)data;
	f->facts.prompt = TRUE;
	f->facts.prompt_id = 7;
	f->facts.prompt_quest = g_strdup("S0000001");
	f->facts.n_foes = 1;
	/* the prompt comes before the fight; without its answer: wait */
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_NONE);
	f->judgments.prompt_id = 7;
	f->judgments.prompt_yes = 0.9;
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_ANSWER);
	g_assert_cmpint(f->action.number, ==, 0);
	f->judgments.prompt_yes = 0.1;
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_ANSWER);
	g_assert_cmpint(f->action.number, ==, 1);
	/* an answer about another prompt is not this one's */
	f->judgments.prompt_id = 6;
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_NONE);
}

static void
test_fight_flee_loot_rest(
	Fx            *f,
	gconstpointer  data
){
	(void)data;
	f->facts.n_foes = 1;
	g_strlcpy(f->facts.foes[0].name, "Rat", sizeof f->facts.foes[0].name);
	f->facts.foes[0].distance = 5.0f;
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_FIGHT);

	/* the model advises flight: only inside, and never in god mode */
	f->judgments.flee = 0.9;
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_FIGHT);
	f->facts.space = LF_SPACE_DUNGEON;
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_FLEE);
	f->facts.god_mode = TRUE;
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_FIGHT);
	f->facts.god_mode = FALSE;

	/* after the fight: the bodies, twice at most */
	f->facts.n_foes = 0;
	f->facts.n_loot = 2;
	f->memory.fought = TRUE;
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_LOOT);
	f->memory.loots = 2;
	g_assert_cmpint(decide(f), !=, LF_BRAIN_ACTION_LOOT);

	/* wounded: rest */
	f->facts.health = 0.2;
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_REST);
	f->facts.god_mode = TRUE;
	g_assert_cmpint(decide(f), !=, LF_BRAIN_ACTION_REST);
}

static void
test_letters_read(
	Fx            *f,
	gconstpointer  data
){
	(void)data;
	f->facts.n_unread = 1;
	f->facts.unread[0] = 4242;
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_READ);
	g_assert_cmpint(f->action.number, ==, 4242);
}

/* =========================================================================
 * A guild
 * ========================================================================= */

static void
test_guild_stages(
	Fx            *f,
	gconstpointer  data
){
	(void)data;
	set_goal(f, "guild:The Fighters Guild");

	/* in the Hold: out first, then the trip */
	g_free(f->facts.location);
	f->facts.location = g_strdup("Privateer's Hold");
	f->facts.space = LF_SPACE_DUNGEON;
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_LEAVE);
	f->facts.space = LF_SPACE_EXTERIOR;
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_TRAVEL);
	g_assert_cmpstr(f->action.target, ==, "Daggerfall");

	/* in town: the hall, by day */
	g_free(f->facts.location);
	f->facts.location = g_strdup("Daggerfall");
	f->facts.hall_open = FALSE;
	f->facts.night = TRUE;
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_ENTER);
	g_assert_cmpstr(f->action.target, ==, "@tavern");
	f->facts.night = FALSE;
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_WAIT);
	g_assert_cmpint(f->action.number, ==, 12);
	f->facts.hall_open = TRUE;
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_ENTER);
	g_assert_cmpstr(f->action.target, ==, "The Fighters Guild");
	/* open by night, but a walk to its door failed: the night in a tavern */
	f->facts.night = TRUE;
	f->memory.door_fails = 1;
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_ENTER);
	g_assert_cmpstr(f->action.target, ==, "@tavern");
	f->facts.night = FALSE;
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_ENTER);
	g_assert_cmpstr(f->action.target, ==, "The Fighters Guild");
	f->memory.door_fails = 0;

	/* inside: join, then work */
	f->facts.in_hall = TRUE;
	f->facts.space = LF_SPACE_INTERIOR;
	f->facts.faction = 41;
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_JOIN);
	g_assert_cmpint(f->action.number, ==, 41);
	/* a temple that refused the standing: gifts, then the service again */
	f->memory.join_refused = TRUE;
	f->facts.temple = TRUE;
	f->facts.gold = 500;
	f->facts.reputation = -2;
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_DONATE);
	g_assert_cmpint(f->action.number, ==, LF_BRAIN_DONATION);
	/* the standing back at 0: the service again */
	f->facts.reputation = 0;
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_JOIN);
	f->facts.reputation = -2;
	f->facts.gold = 0;
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_JOIN);
	/* a guild that refused the standing: its non-members' work; none
	 * today, time passes; the standing back, the join again */
	f->facts.temple = FALSE;
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_ASK_WORK);
	f->memory.work_failed_day = f->facts.day;
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_WAIT);
	f->facts.reputation = 0;
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_JOIN);
	f->memory.work_failed_day = -1;
	f->memory.join_refused = FALSE;
	f->facts.temple = FALSE;
	f->facts.member = TRUE;
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_ASK_WORK);

	/* the work runs: the quest stage */
	f->facts.goal_uid = 9;
	f->facts.goal_status = 1;
	add_quest(f, 9, "M0B00Y00", LF_QUEST_OBJECTIVE_TALK_TO, LF_QUEST_WAYPOINT_STEP_TRAVEL);
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_FOLLOW);
	g_assert_cmpint(f->action.number, ==, 9);

	/* it succeeded but paid no standing: more work */
	f->memory.work_reputation = 10;
	f->facts.reputation = 10;
	f->facts.goal_status = 2;
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_ASK_WORK);
	/* it succeeded and the standing rose: done */
	f->facts.reputation = 15;
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_DONE);
}

/* foes about sent the brain to a tavern: it waits there; endless waits
 * there are a stall */
static void
test_tavern_wait_ends(
	Fx            *f,
	gconstpointer  data
){
	(void)data;
	set_goal(f, "opening");
	f->memory.rest_refused = TRUE;
	f->facts.in_tavern = TRUE;
	f->facts.space = LF_SPACE_INTERIOR;
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_WAIT);
	/* stalled, even with foes about */
	f->memory.idle_waits = LF_BRAIN_MAX_IDLE_WAITS;
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_FAIL);
}

/* a new character's weapon is in the pack: in hand before the fight */
static void
test_weapon_in_hand(
	Fx            *f,
	gconstpointer  data
){
	(void)data;
	f->facts.pack_weapon = 97;
	f->facts.n_foes = 1;
	g_strlcpy(f->facts.foes[0].name, "Wraith", sizeof f->facts.foes[0].name);
	f->facts.foes[0].distance = 3.0f;
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_EQUIP);
	g_assert_cmpint(f->action.number, ==, 97);
	/* in hand: the fight */
	f->facts.pack_weapon = 0;
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_FIGHT);
}

/* the same walk stuck outside again and again: a trip into the town */
static void
test_unstick_by_trip(
	Fx            *f,
	gconstpointer  data
){
	(void)data;
	set_goal(f, "guild:The Thieves Guild");
	g_free(f->memory.last_failed);
	f->memory.last_failed = g_strdup("approach: stuck");
	f->memory.same_failures = LF_BRAIN_UNSTICK_AFTER;
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_TRAVEL);
	g_assert_cmpstr(f->action.target, ==, "Daggerfall");
	/* not every failure: only at each multiple */
	f->memory.same_failures = LF_BRAIN_UNSTICK_AFTER + 1;
	g_assert_cmpint(decide(f), !=, LF_BRAIN_ACTION_TRAVEL);
	/* indoors it is not a trip */
	f->memory.same_failures = LF_BRAIN_UNSTICK_AFTER;
	f->facts.space = LF_SPACE_INTERIOR;
	g_assert_cmpint(decide(f), !=, LF_BRAIN_ACTION_TRAVEL);
}

/* failures taking turns: time passes every LF_BRAIN_FAIL_STREAK_WAIT */
static void
test_fail_streak_waits(
	Fx            *f,
	gconstpointer  data
){
	(void)data;
	set_goal(f, "guild:The Thieves Guild");
	f->memory.fail_streak = LF_BRAIN_FAIL_STREAK_WAIT;
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_WAIT);
	g_assert_cmpint(f->action.number, ==, 14);
	/* waited at this streak already: on */
	f->memory.streak_waited = LF_BRAIN_FAIL_STREAK_WAIT;
	g_assert_cmpint(decide(f), !=, LF_BRAIN_ACTION_WAIT);
	f->memory.fail_streak = LF_BRAIN_FAIL_STREAK_WAIT + 1;
	g_assert_cmpint(decide(f), !=, LF_BRAIN_ACTION_WAIT);
	/* the waits did not help: the last save */
	f->memory.fail_streak = LF_BRAIN_FAIL_STREAK_RELOAD;
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_RELOAD);
}

/* Direnni Tower with Recall: its anchor at the door, Recall out of
 * Medora's chamber, each cast's choice taken */
/* trips refused for foes the fights do not beat, Recall's anchor
 * elsewhere: back to it; never an anchor in the wilderness */
/* a poison working (it drains attributes): Cure Poison cast on the
 * player, bought first in a Mages Guild */
static void
test_cure_poison(
	Fx            *f,
	gconstpointer  data
){
	(void)data;
	set_goal(f, "mainquest");
	f->facts.poisons = 2;
	f->facts.max_magicka_points = 80;
	f->facts.magicka_points = 80;
	/* in the book: cast on the player (number 0) */
	f->facts.has_cure_poison = TRUE;
	g_strlcpy(f->facts.cure_poison_spell, "Cure Poison", sizeof f->facts.cure_poison_spell);
	f->facts.cure_poison_cost = 20;
	g_assert_cmpstr(lf_brain_decide(&f->facts, &f->judgments, &f->goal, &f->memory, &f->action), ==, "cure-poison");
	g_assert_cmpint(f->action.kind, ==, LF_BRAIN_ACTION_CAST);
	g_assert_cmpstr(f->action.target, ==, "Cure Poison");
	g_assert_cmpint(f->action.number, ==, 0);
	/* silenced: not */
	f->facts.silenced = TRUE;
	g_assert_cmpstr(lf_brain_decide(&f->facts, &f->judgments, &f->goal, &f->memory, &f->action), !=, "cure-poison");
	f->facts.silenced = FALSE;
	/* not in the book: bought in the Mages Guild the player is in */
	f->facts.has_cure_poison = FALSE;
	f->facts.cure_poison_price = 80;
	f->facts.gold = 500;
	f->facts.in_mages_hall = TRUE;
	f->facts.space = LF_SPACE_INTERIOR;
	f->facts.hour = 14;
	g_assert_cmpstr(lf_brain_decide(&f->facts, &f->judgments, &f->goal, &f->memory, &f->action), ==, "cure-poison");
	g_assert_cmpint(f->action.kind, ==, LF_BRAIN_ACTION_BUY_SPELL);
	g_assert_cmpstr(f->action.target, ==, "Cure-Poison");
	/* no poison: nothing of it */
	f->facts.poisons = 0;
	g_assert_cmpstr(lf_brain_decide(&f->facts, &f->judgments, &f->goal, &f->memory, &f->action), !=, "cure-poison");
}

/* in a building the walk to its person found no path twice: out, and in
 * again at the door; not past a few stalls */
static void
test_no_path_inside(
	Fx            *f,
	gconstpointer  data
){
	LfBrainQuest *quest;

	(void)data;
	set_goal(f, "mainquest");
	quest = add_quest(f, 10, "S0000010", LF_QUEST_OBJECTIVE_DELIVER, LF_QUEST_WAYPOINT_STEP_TARGET);
	quest->carried = TRUE;
	quest->holds_item = TRUE;
	g_free(quest->objective);
	quest->objective = g_strdup("Bring Buckler to Soger at The Nhej Residence in Mesehret");
	f->facts.focus = 10;
	f->facts.space = LF_SPACE_INTERIOR;
	f->memory.last_failed = g_strdup("follow-waypoint: no path");
	f->memory.same_failures = 2;
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_LEAVE);
	/* stalled on three times: the waits instead */
	g_hash_table_replace(f->memory.bare_tries, g_strdup_printf("stall:%s", quest->objective),
	                     GUINT_TO_POINTER(LF_BRAIN_STALLS_FOR_DAYS));
	g_assert_cmpint(decide(f), !=, LF_BRAIN_ACTION_LEAVE);
}

/* stalled on for days: the day's wait ends by day, not at the night's hour
 * it started in (Princess Elysana's audience, 40 nights) */
static void
test_stall_wait_by_day(
	Fx            *f,
	gconstpointer  data
){
	LfBrainQuest *quest;

	(void)data;
	set_goal(f, "mainquest");
	quest = add_quest(f, 8, "S0000999", LF_QUEST_OBJECTIVE_TALK_TO, LF_QUEST_WAYPOINT_STEP_TARGET);
	g_free(quest->objective);
	quest->objective = g_strdup("Speak with Princess Elysana at Princess Elysana");
	f->facts.focus = 8;
	f->facts.space = LF_SPACE_INTERIOR;
	f->facts.hour = 2;
	f->facts.night = TRUE;
	g_hash_table_replace(f->memory.tries, g_strdup_printf("8:%s:%d", quest->task != NULL ? quest->task : "",
	                                                      (gint)LF_QUEST_OBJECTIVE_TALK_TO),
	                     GUINT_TO_POINTER(LF_BRAIN_OBJECTIVE_TRIES));
	g_hash_table_replace(f->memory.bare_tries, g_strdup_printf("stall:%s", quest->objective),
	                     GUINT_TO_POINTER(LF_BRAIN_STALLS_FOR_DAYS));
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_WAIT);
	g_assert_cmpint(f->action.number, ==, 12);
	/* past twice the days' stalls, a try every third day: none yet today,
	 * the wait all the same (stall 7) */
	{
		g_autofree gchar *tried = g_strdup_printf("8:%s:%d", quest->task != NULL ? quest->task : "",
		                                          (gint)LF_QUEST_OBJECTIVE_TALK_TO);

		g_hash_table_remove(f->memory.tries, tried);
	}
	g_hash_table_replace(f->memory.bare_tries, g_strdup_printf("stall:%s", quest->objective),
	                     GUINT_TO_POINTER(2 * LF_BRAIN_STALLS_FOR_DAYS + 1));
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_WAIT);
	/* ... on the third day, the try */
	g_hash_table_replace(f->memory.bare_tries, g_strdup_printf("stall:%s", quest->objective),
	                     GUINT_TO_POINTER(3 * LF_BRAIN_STALLS_FOR_DAYS));
	g_assert_cmpint(decide(f), !=, LF_BRAIN_ACTION_WAIT);
	/* on the days' waits, a try a day: the walk there and the meeting
	 * (one try, the walk: the meeting still) */
	g_hash_table_replace(f->memory.bare_tries, g_strdup_printf("stall:%s", quest->objective),
	                     GUINT_TO_POINTER(LF_BRAIN_STALLS_FOR_DAYS));
	g_hash_table_replace(f->memory.tries, g_strdup_printf("8:%s:%d", quest->task != NULL ? quest->task : "",
	                                                      (gint)LF_QUEST_OBJECTIVE_TALK_TO),
	                     GUINT_TO_POINTER(1));
	g_assert_cmpint(decide(f), !=, LF_BRAIN_ACTION_WAIT);
	g_hash_table_replace(f->memory.tries, g_strdup_printf("8:%s:%d", quest->task != NULL ? quest->task : "",
	                                                      (gint)LF_QUEST_OBJECTIVE_TALK_TO),
	                     GUINT_TO_POINTER(2));
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_WAIT);
}

static void
test_recall_shadowed(
	Fx            *f,
	gconstpointer  data
){
	(void)data;
	set_goal(f, "mainquest");
	add_quest(f, 7, "S0000999", LF_QUEST_OBJECTIVE_TALK_TO, LF_QUEST_WAYPOINT_STEP_TARGET);
	g_free(f->facts.location);
	f->facts.location = g_strdup("");
	f->facts.space = LF_SPACE_EXTERIOR;
	f->facts.has_recall = TRUE;
	g_strlcpy(f->facts.recall_spell, "Recall", sizeof f->facts.recall_spell);
	f->facts.recall_cost = 40;
	f->facts.magicka_points = 75;
	f->facts.max_magicka_points = 75;
	f->facts.has_tavern = FALSE;
	/* the wilderness has no name: no anchor there */
	g_assert_cmpint(decide(f), !=, LF_BRAIN_ACTION_RECALL);
	/* anchored at a dungeon's door, the trips refused: back to it */
	f->facts.anchored = TRUE;
	f->memory.anchor_location = g_strdup("Privateer's Hold");
	f->memory.trips_blocked = LF_BRAIN_TRIPS_BLOCKED_RECALL - 1;
	g_assert_cmpint(decide(f), !=, LF_BRAIN_ACTION_RECALL);
	f->memory.trips_blocked = LF_BRAIN_TRIPS_BLOCKED_RECALL;
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_RECALL);
	g_assert_cmpint(f->action.number, ==, 1);
	/* short of its spell points, or silenced: not cast */
	f->facts.magicka_points = 10;
	g_assert_cmpint(decide(f), !=, LF_BRAIN_ACTION_RECALL);
	f->facts.magicka_points = 75;
	f->facts.silenced = TRUE;
	g_assert_cmpint(decide(f), !=, LF_BRAIN_ACTION_RECALL);
	f->facts.silenced = FALSE;
	/* already at the anchor: nothing to go back to */
	g_free(f->facts.location);
	f->facts.location = g_strdup("Privateer's Hold");
	g_assert_cmpint(decide(f), !=, LF_BRAIN_ACTION_RECALL);
}

static void
test_recall_out(
	Fx            *f,
	gconstpointer  data
){
	LfBrainQuest *quest;

	(void)data;
	set_goal(f, "mainquest");
	quest = add_quest(f, 7, "S0000999", LF_QUEST_OBJECTIVE_TALK_TO, LF_QUEST_WAYPOINT_STEP_TARGET);
	g_free(quest->objective);
	quest->objective = g_strdup("Speak with Medora at Direnni Tower");
	g_free(f->facts.location);
	f->facts.location = g_strdup("Direnni Tower");
	f->facts.space = LF_SPACE_DUNGEON;
	f->facts.has_recall = TRUE;
	g_strlcpy(f->facts.recall_spell, "Recall", sizeof f->facts.recall_spell);
	f->facts.recall_cost = 40;
	f->facts.magicka_points = 75;
	f->facts.max_magicka_points = 75;
	g_assert_true(lf_brain_needs_recall(&f->facts));
	/* without it and short of its price, outside: the gold first, not
	 * the tower (a run trapped in Medora's chamber 1080 failures long) */
	f->facts.has_recall = FALSE;
	f->facts.recall_price = 300;
	f->facts.gold = 100;
	f->facts.space = LF_SPACE_EXTERIOR;
	g_assert_cmpstr(lf_brain_decide(&f->facts, &f->judgments, &f->goal, &f->memory, &f->action), !=, "quest");
	f->facts.has_recall = TRUE;
	f->facts.gold = 0;
	f->facts.space = LF_SPACE_DUNGEON;
	/* at the door: the anchor, unless silenced */
	f->facts.exit_walkable = TRUE;
	f->facts.silenced = TRUE;
	g_assert_cmpint(decide(f), !=, LF_BRAIN_ACTION_RECALL);
	f->facts.silenced = FALSE;
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_RECALL);
	g_assert_cmpstr(f->action.target, ==, "Recall");
	g_assert_cmpint(f->action.number, ==, 0);
	/* outside the tower, before going in: the anchor too (not in a
	 * town's streets) */
	f->facts.space = LF_SPACE_EXTERIOR;
	f->facts.in_town = TRUE;
	f->facts.has_tavern = FALSE;
	f->facts.exit_walkable = FALSE;
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_RECALL);
	g_assert_cmpint(f->action.number, ==, 0);
	f->facts.has_tavern = TRUE;
	g_assert_cmpint(decide(f), !=, LF_BRAIN_ACTION_RECALL);
	f->facts.has_tavern = FALSE;
	f->facts.in_town = FALSE;
	f->facts.space = LF_SPACE_DUNGEON;
	f->facts.exit_walkable = TRUE;
	/* its choice waits: the anchor */
	f->memory.recall_intent = 0;
	f->facts.teleport_choice = TRUE;
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_CHOOSE);
	g_assert_cmpint(f->action.number, ==, 0);
	f->facts.teleport_choice = FALSE;
	/* anchored here: no second anchor */
	f->facts.anchored = TRUE;
	f->memory.anchor_location = g_strdup("Direnni Tower");
	g_assert_cmpint(decide(f), !=, LF_BRAIN_ACTION_RECALL);
	/* one exit walk with no path, the exit not walked to from here:
	 * Recall at once */
	g_free(f->memory.last_failed);
	f->memory.last_failed = g_strdup("leave: exit: no path");
	f->memory.same_failures = 1;
	f->facts.exit_checked = TRUE;
	f->facts.exit_walkable = FALSE;
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_RECALL);
	g_assert_cmpint(f->action.number, ==, 1);
	/* an exit walk that ran out of time there: the same */
	g_free(f->memory.last_failed);
	f->memory.last_failed = g_strdup("leave: exit: timed out");
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_RECALL);
	/* a quest's walk to the exit with no path (lf-brain.c records it
	 * as an exit's): the same */
	g_free(f->memory.last_failed);
	f->memory.last_failed = g_strdup("follow-waypoint: no path (exit: no path)");
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_RECALL);
	g_free(f->memory.last_failed);
	f->memory.last_failed = g_strdup("leave: exit: no path");
	/* ... but not where the exit is walked to (a door in the way) */
	f->facts.exit_walkable = TRUE;
	g_assert_cmpint(decide(f), !=, LF_BRAIN_ACTION_RECALL);
	f->facts.exit_checked = FALSE;
	/* no walk back from the chamber: Recall to the anchor, not a load */
	f->facts.exit_walkable = FALSE;
	g_free(f->memory.last_failed);
	f->memory.last_failed = g_strdup("exit: no path");
	f->memory.same_failures = LF_BRAIN_TRAPPED;
	f->memory.fail_streak = LF_BRAIN_TRAPPED;
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_RECALL);
	g_assert_cmpint(f->action.number, ==, 1);
	f->memory.recall_intent = 1;
	f->facts.teleport_choice = TRUE;
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_CHOOSE);
	g_assert_cmpint(f->action.number, ==, 1);
	/* the anchor gone: the choice closed */
	f->facts.anchored = FALSE;
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_CHOOSE);
	g_assert_cmpint(f->action.number, ==, -1);
	f->facts.teleport_choice = FALSE;
	f->facts.anchored = TRUE;
	/* silenced: time passes */
	f->facts.silenced = TRUE;
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_WAIT);
	f->facts.silenced = FALSE;
	/* short of spell points: a rest for them */
	f->facts.magicka_points = 10;
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_WAIT);
	/* without Recall: the save at the door */
	f->facts.has_recall = FALSE;
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_RELOAD);
}

/* walled in, a vampire by night: the trip at once, not the morning (the
 * morning and the dusk were waited for in turn, nine game days) */
static void
test_walled_in_vampire(
	Fx            *f,
	gconstpointer  data
){
	(void)data;
	set_goal(f, "mainquest");
	g_free(f->facts.location);
	f->facts.location = g_strdup("Daggerfall");
	f->facts.space = LF_SPACE_EXTERIOR;
	f->facts.in_town = TRUE;
	f->facts.night = TRUE;
	f->memory.street_stuck = LF_BRAIN_STREET_STUCK;
	/* (the morning waited for, in a tavern: no trip) */
	g_assert_cmpint(decide(f), !=, LF_BRAIN_ACTION_TRAVEL);
	f->facts.vampire = TRUE;
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_TRAVEL);
	/* by day the sun burns: the dusk */
	f->facts.night = FALSE;
	f->facts.sun_burns = TRUE;
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_WAIT);
	/* a trip refused at 17, the brain's night begun but not the dusk:
	 * the dusk waited for, not the trip again */
	f->memory.street_stuck = 0;
	f->facts.night = TRUE;
	f->facts.hour = 17;
	g_free(f->memory.last_failed);
	f->memory.last_failed = g_strdup("travel: You would be burned by the sun if you travelled by day.");
	f->memory.same_failures = 1;
	(void)decide(f);
	g_assert_true(g_str_has_prefix(f->action.why, "a vampire travels by night: the dusk"));
}

/* Recall bought wherever the story goes once the purse pays (the way out
 * of any dungeon's trap), not only for Direnni Tower */
static void
test_recall_bought(
	Fx            *f,
	gconstpointer  data
){
	(void)data;
	set_goal(f, "mainquest");
	f->facts.level = 6;
	f->facts.gold = 1000;
	f->facts.recall_price = 300;
	f->facts.recall_cost = 40;
	f->facts.max_magicka_points = 75;
	(void)add_quest(f, 4, "S0000999", LF_QUEST_OBJECTIVE_TALK_TO, LF_QUEST_WAYPOINT_STEP_TRAVEL);
	f->facts.focus = 4;
	f->facts.space = LF_SPACE_INTERIOR;
	f->facts.in_mages_hall = TRUE;
	g_assert_false(lf_brain_needs_recall(&f->facts));
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_BUY_SPELL);
	g_assert_cmpstr(f->action.target, ==, "Teleport-Effect");
	/* short of its price: no detour for it */
	f->facts.gold = 100;
	g_assert_cmpint(decide(f), !=, LF_BRAIN_ACTION_BUY_SPELL);
	/* the guild's work under way: still bought in a Mages Guild hall */
	{
		LfBrainQuest *work = add_quest(f, 30, "M0B00Y00", LF_QUEST_OBJECTIVE_DEFEAT, LF_QUEST_WAYPOINT_STEP_TRAVEL);

		(void)work;
		f->facts.goal_uid = 30;
		f->facts.goal_status = 1;
		f->facts.gold = 1000;
		g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_BUY_SPELL);
	}
}

/* no way out of a dungeon again and again: the save at its door */
static void
test_trapped_reloads(
	Fx            *f,
	gconstpointer  data
){
	(void)data;
	set_goal(f, "mainquest");
	f->facts.space = LF_SPACE_DUNGEON;
	g_free(f->memory.last_failed);
	f->memory.last_failed = g_strdup("exit: no path");
	f->memory.same_failures = LF_BRAIN_TRAPPED;
	f->memory.fail_streak = LF_BRAIN_TRAPPED;
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_RELOAD);
	g_assert_cmpstr(f->action.target, ==, "brain-entry");
	/* a walk that ends stuck in a dungeon (a pit's climb) is a trap too */
	g_free(f->memory.last_failed);
	f->memory.last_failed = g_strdup("exit: stuck");
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_RELOAD);
	g_assert_cmpstr(f->action.target, ==, "brain-entry");
	/* the save at the door loaded twice, still trapped: the stage's save */
	f->memory.entry_traps = 2;
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_RELOAD);
	g_assert_null(f->action.target);
	f->memory.entry_traps = 0;
	/* an exit that sticks in a building (a tavern a run never left) too */
	f->facts.space = LF_SPACE_INTERIOR;
	g_free(f->memory.last_failed);
	f->memory.last_failed = g_strdup("travel: exit: stuck");
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_RELOAD);
	g_assert_cmpstr(f->action.target, ==, "brain-entry");
	/* outside it is no trap */
	f->facts.space = LF_SPACE_EXTERIOR;
	g_assert_cmpint(decide(f), !=, LF_BRAIN_ACTION_RELOAD);
}

/* a run stalled again and again inside: out first, then a day at a time */
static void
test_stalled_run_leaves(
	Fx            *f,
	gconstpointer  data
){
	LfBrainQuest *quest;
	g_autofree gchar *tries_key = NULL;

	(void)data;
	set_goal(f, "guild:The Fighters Guild");
	f->facts.member = TRUE;
	f->facts.goal_uid = 9;
	f->facts.goal_status = 1;
	quest = add_quest(f, 9, "M0B00Y00", LF_QUEST_OBJECTIVE_DEFEAT, LF_QUEST_WAYPOINT_STEP_TARGET);
	f->facts.space = LF_SPACE_DUNGEON;
	f->facts.in_town = FALSE;
	tries_key = g_strdup_printf("%" G_GUINT64_FORMAT ":%s:%d", quest->uid, quest->task, (gint)quest->kind);
	g_hash_table_replace(f->memory.tries, g_steal_pointer(&tries_key), GUINT_TO_POINTER(LF_BRAIN_OBJECTIVE_TRIES));
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_WAIT);
	g_hash_table_replace(f->memory.bare_tries, g_strdup_printf("stall:%s", quest->objective),
	                     GUINT_TO_POINTER(LF_BRAIN_STALLS_FOR_DAYS));
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_LEAVE);
	f->facts.space = LF_SPACE_EXTERIOR;
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_WAIT);
	g_assert_cmpint(f->action.number, ==, (f->facts.hour + 23) % 24);
}

/* the main quest's level gate: a lesson at the Fighters Guild when one
 * is due, the guild's work between lessons */
static void
test_level_lessons(
	Fx            *f,
	gconstpointer  data
){
	LfBrainQuest *story;

	(void)data;
	set_goal(f, "mainquest");
	story = add_quest(f, 5, "S0000999", LF_QUEST_OBJECTIVE_CLEAR_LEVEL, LF_QUEST_WAYPOINT_STEP_NONE);
	story->objs[0].kind = LF_QUEST_OBJECTIVE_CLEAR_LEVEL;
	story->objs[0].total = 3;
	story->n_objs = 1;
	f->facts.level = 1;
	f->facts.in_hall = TRUE;
	f->facts.hall_open = TRUE;
	f->facts.space = LF_SPACE_INTERIOR;
	f->facts.faction = 41;
	f->facts.member = TRUE;
	f->facts.train_skill = (gint)LF_SKILL_LONG_BLADE;
	f->facts.game_seconds = 100000;
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_TRAIN);
	g_assert_cmpint(f->action.number, ==, LF_SKILL_LONG_BLADE);

	/* the purse short of a lesson, loot carried: a store first */
	f->facts.train_skill = -1;
	f->facts.train_price = 100;
	f->facts.gold = 30;
	f->facts.loot_value = 80;
	f->facts.in_town = TRUE;
	f->facts.has_tavern = TRUE;
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_LEAVE);
	f->facts.space = LF_SPACE_EXTERIOR;
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_ENTER);
	g_assert_cmpstr(f->action.target, ==, "@store");
	f->facts.space = LF_SPACE_INTERIOR;
	f->facts.in_store = TRUE;
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_SELL);
	f->facts.in_store = FALSE;
	f->facts.loot_value = 0;
	/* no loot left: a loan at a bank */
	f->facts.in_bank = TRUE;
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_BORROW);
	g_assert_cmpint(f->action.number, ==, LF_BRAIN_LOAN);
	f->facts.in_bank = FALSE;
	f->facts.gold = 500;
	f->facts.train_skill = (gint)LF_SKILL_LONG_BLADE;
	/* a lesson an hour ago: work instead */
	f->memory.trained_at = f->facts.game_seconds - 3600;
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_ASK_WORK);
	/* twelve hours on: the next lesson */
	f->facts.game_seconds += LF_BRAIN_TRAIN_COOLDOWN;
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_TRAIN);
	/* nothing the purse pays for: work */
	f->facts.train_skill = -1;
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_ASK_WORK);
	/* a small purse alone takes no loan; after a court's fine it does */
	f->facts.gold = LF_BRAIN_GOLD_RESERVE - 1;
	f->facts.in_bank = TRUE;
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_ASK_WORK);
	f->memory.sentenced = 1;
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_BORROW);
	f->facts.in_bank = FALSE;
}

static void
test_initiation_crimes(
	Fx            *f,
	gconstpointer  data
){
	(void)data;
	set_goal(f, "guild:The Thieves Guild");
	/* which crime: the model's */
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_NONE);
	f->judgments.crime = g_strdup("pickpocketing");
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_CRIME);
	g_assert_cmpstr(f->action.target, ==, "pickpocketing");
	/* by night the streets are empty */
	f->facts.hour = 23;
	f->facts.night = TRUE;
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_ENTER);
	/* the guild means to write: wait outside by day */
	f->facts.hour = 12;
	f->facts.night = FALSE;
	f->facts.crime_letter = TRUE;
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_WAIT);
	/* a member: done */
	f->facts.member = TRUE;
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_DONE);
}

/* =========================================================================
 * The quest stage
 * ========================================================================= */

static void
test_quest_objectives(
	Fx            *f,
	gconstpointer  data
){
	LfBrainQuest *quest;

	(void)data;
	quest = add_quest(f, 5, "S0000001", LF_QUEST_OBJECTIVE_TALK_TO, LF_QUEST_WAYPOINT_STEP_TARGET);
	f->facts.focus = 5;
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_MEET);
	quest->kind = LF_QUEST_OBJECTIVE_GET_ITEM;
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_TAKE);
	quest->kind = LF_QUEST_OBJECTIVE_DEFEAT;
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_DEFEAT);
	quest->step = LF_QUEST_WAYPOINT_STEP_ENTER;
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_FOLLOW);
	quest->step = LF_QUEST_WAYPOINT_STEP_NONE;
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_WAIT);

	/* a person behind doors locked at this hour: no lock picked, time passes */
	quest->kind = LF_QUEST_OBJECTIVE_TALK_TO;
	quest->step = LF_QUEST_WAYPOINT_STEP_ENTER;
	quest->site_locked = TRUE;
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_WAIT);
	quest->step = LF_QUEST_WAYPOINT_STEP_TARGET;
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_MEET);
	quest->site_locked = FALSE;
	quest->kind = LF_QUEST_OBJECTIVE_DEFEAT;

	/* not the focus: made the focus first, when the log knows where an
	 * objective is (the guidance's focus is only ever such a run) */
	f->facts.focus = 0;
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_FOCUS);
	/* ... else played as it is (the King of Worms, the layout's own) */
	quest->objs[0].sited = FALSE;
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_DEFEAT);
	quest->objs[0].sited = TRUE;
	f->facts.focus = 5;

	/* tried enough while the quest stays as it is: time passes */
	quest->step = LF_QUEST_WAYPOINT_STEP_TARGET;
	g_hash_table_replace(f->memory.tries, g_strdup_printf("5:S.01:%d", (gint)LF_QUEST_OBJECTIVE_DEFEAT),
	                     GUINT_TO_POINTER(LF_BRAIN_OBJECTIVE_TRIES));
	g_assert_cmpuint(lf_brain_memory_tries(&f->memory, 5, "S.01", LF_QUEST_OBJECTIVE_DEFEAT), ==,
	                 LF_BRAIN_OBJECTIVE_TRIES);
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_WAIT);

	/* too many waits with nothing to do: the goal fails */
	f->memory.idle_waits = LF_BRAIN_MAX_IDLE_WAITS;
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_FAIL);
}

static void
test_opening_news(
	Fx            *f,
	gconstpointer  data
){
	LfBrainQuest *quest;

	(void)data;
	set_goal(f, "opening");
	/* Brisienna's quest without a site: waiting in town by day */
	quest = add_quest(f, 3, "_BRISIEN", LF_QUEST_OBJECTIVE_TALK_TO, LF_QUEST_WAYPOINT_STEP_NONE);
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_WAIT);
	/* by night in the tavern */
	f->facts.night = TRUE;
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_ENTER);
	/* a dungeon's few houses have no tavern: the night where it stands */
	f->facts.has_tavern = FALSE;
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_WAIT);
	/* not a "town" wait: the hands walk a refused rest away from the foes */
	g_assert_null(f->action.extra);
	f->facts.has_tavern = TRUE;
	f->facts.space = LF_SPACE_INTERIOR;
	f->facts.in_tavern = TRUE;
	f->facts.in_town = FALSE;
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_WAIT);
	/* by day out again */
	f->facts.night = FALSE;
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_LEAVE);
	/* the letter told where she is: to her */
	quest->step = LF_QUEST_WAYPOINT_STEP_ENTER;
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_FOLLOW);
	/* met: done */
	f->facts.goal_uid = 3;
	f->facts.goal_status = 2;
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_DONE);
}

static void
test_endings(
	Fx            *f,
	gconstpointer  data
){
	(void)data;
	set_goal(f, "ending:blades");
	f->facts.game_completed = TRUE;
	f->facts.ending = g_strdup("blades");
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_DONE);
	g_free(f->facts.ending);
	f->facts.ending = g_strdup("underking");
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_FAIL);
}

/* the Crux's chapter: Levitate from the Mages Guild first (by day) */
static void
test_crux_levitate(
	Fx            *f,
	gconstpointer  data
){
	(void)data;
	set_goal(f, "mainquest");
	f->facts.level = 12;
	f->facts.gold = 5000;
	f->facts.levitate_price = 400;
	(void)add_quest(f, 16, "S0000016", LF_QUEST_OBJECTIVE_GO_TO, LF_QUEST_WAYPOINT_STEP_TRAVEL);
	f->facts.focus = 16;
	/* in town without a hall: to Daggerfall's */
	f->facts.space = LF_SPACE_EXTERIOR;
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_TRAVEL);
	/* a hall here: in */
	f->facts.has_mages_hall = TRUE;
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_ENTER);
	g_assert_cmpstr(f->action.target, ==, "The Mages Guild");
	/* before the hall opens (11): its hours waited for, not its door tried */
	f->facts.hour = 10;
	g_assert_cmpint(decide(f), !=, LF_BRAIN_ACTION_ENTER);
	g_assert_cmpint(decide(f), !=, LF_BRAIN_ACTION_FOLLOW);
	f->facts.hour = 13;
	/* inside: bought */
	f->facts.space = LF_SPACE_INTERIOR;
	f->facts.in_mages_hall = TRUE;
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_BUY_SPELL);
	g_assert_cmpstr(f->action.target, ==, "Levitate");
	/* the purse short: the gold first, not the quest's trip */
	f->facts.gold = 100;
	g_assert_cmpint(decide(f), !=, LF_BRAIN_ACTION_BUY_SPELL);
	g_assert_cmpint(decide(f), !=, LF_BRAIN_ACTION_FOLLOW);
	/* in the book: the quest */
	f->facts.gold = 5000;
	f->facts.has_levitate = TRUE;
	g_assert_cmpint(decide(f), !=, LF_BRAIN_ACTION_BUY_SPELL);
}

/* the level work in a town with the Fighters Guild's hall: there, not
 * back to Daggerfall's */
static void
test_level_work_here(
	Fx            *f,
	gconstpointer  data
){
	(void)data;
	set_goal(f, "mainquest");
	f->facts.level = 3;
	(void)add_quest(f, 4, "S0000999", LF_QUEST_OBJECTIVE_CLEAR_LEVEL, LF_QUEST_WAYPOINT_STEP_NONE);
	f->facts.quests[0].objs[0].kind = LF_QUEST_OBJECTIVE_CLEAR_LEVEL;
	f->facts.quests[0].objs[0].total = 5;
	f->facts.quests[0].n_objs = 1;
	g_free(f->facts.location);
	f->facts.location = g_strdup("Wayrest");
	f->facts.space = LF_SPACE_EXTERIOR;
	f->facts.in_town = TRUE;
	f->facts.faction = 41;
	f->facts.member = TRUE;
	f->facts.hall_open = TRUE;
	/* no hall here: the trip to Daggerfall's */
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_TRAVEL);
	/* Wayrest's hall: in */
	f->facts.has_hall = TRUE;
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_ENTER);
	g_assert_cmpstr(f->action.target, ==, "The Fighters Guild");
	/* in the hall with the guild's run under way: that run; given up
	 * (stalled on six times): new work, not its clock waited out */
	{
		LfBrainQuest *work = add_quest(f, 30, "M0B00Y00", LF_QUEST_OBJECTIVE_DEFEAT, LF_QUEST_WAYPOINT_STEP_TRAVEL);

		g_free(work->objective);
		work->objective = g_strdup("Defeat Harpy at The Tomb of Darkulyth");
		f->facts.in_hall = TRUE;
		f->facts.space = LF_SPACE_INTERIOR;
		f->facts.goal_uid = 30;
		f->facts.goal_status = 1;
		(void)decide(f);
		g_assert_cmpint(f->action.kind, !=, LF_BRAIN_ACTION_ASK_WORK);
		g_hash_table_replace(f->memory.bare_tries, g_strdup("stall:Defeat Harpy at The Tomb of Darkulyth"),
		                     GUINT_TO_POINTER(LF_BRAIN_STALLS_ABANDON));
		g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_ASK_WORK);
		/* nobody had work today: the run's waits, not the asking again */
		f->memory.work_failed_day = f->facts.day;
		g_assert_cmpint(decide(f), !=, LF_BRAIN_ACTION_ASK_WORK);
	}
}

/* a lycanthrope in beast form changes back first; walled in a town's
 * streets, a trip to its gate (by night the morning first) */
static void
test_beast_and_walled_in(
	Fx            *f,
	gconstpointer  data
){
	(void)data;
	set_goal(f, "mainquest");
	f->facts.level = 12;
	(void)add_quest(f, 4, "S0000999", LF_QUEST_OBJECTIVE_TALK_TO, LF_QUEST_WAYPOINT_STEP_ENTER);
	f->facts.focus = 4;
	g_free(f->facts.location);
	f->facts.location = g_strdup("Daggerfall");
	f->facts.space = LF_SPACE_EXTERIOR;
	f->facts.in_town = TRUE;
	f->facts.beast_form = TRUE;
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_HUMAN_FORM);
	/* a full moon: the beast stays, time passes */
	f->facts.full_moon = TRUE;
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_WAIT);
	f->facts.full_moon = FALSE;
	f->facts.beast_form = FALSE;
	/* the pack full: the loot is left */
	f->facts.n_loot = 2;
	f->memory.fought = TRUE;
	f->facts.encumbrance = 1.2;
	g_assert_cmpint(decide(f), !=, LF_BRAIN_ACTION_LOOT);
	f->facts.encumbrance = 0.2;
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_LOOT);
	f->facts.n_loot = 0;
	f->memory.street_stuck = LF_BRAIN_STREET_STUCK;
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_TRAVEL);
	g_assert_cmpstr(f->action.target, ==, "Daggerfall");
	f->facts.night = TRUE;
	g_assert_cmpint(decide(f), !=, LF_BRAIN_ACTION_TRAVEL);
	/* walled in by day as a vampire: no trip the sun refuses, the dusk */
	f->facts.night = FALSE;
	f->facts.sun_burns = TRUE;
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_WAIT);
	f->facts.sun_burns = FALSE;
	/* a vampire's trip refused by day: the dusk waited for */
	f->facts.night = FALSE;
	f->memory.street_stuck = 0;
	g_free(f->memory.last_failed);
	f->memory.last_failed = g_strdup("travel: You would be burned by the sun if you travelled by day.");
	f->memory.same_failures = 1;
	g_assert_cmpstr(lf_brain_decide(&f->facts, &f->judgments, &f->goal, &f->memory, &f->action), ==, "night-trip");
	g_assert_cmpint(f->action.kind, ==, LF_BRAIN_ACTION_WAIT);
	/* a flight without the spell points: a rest for the magicka */
	g_free(f->memory.last_failed);
	f->memory.last_failed = g_strdup("follow-waypoint: cannot fly");
	f->facts.magicka = 0.3;
	g_assert_cmpstr(lf_brain_decide(&f->facts, &f->judgments, &f->goal, &f->memory, &f->action), ==, "magicka");
	g_assert_cmpint(f->action.kind, ==, LF_BRAIN_ACTION_WAIT);
	f->facts.magicka = 1.0;
	g_assert_cmpstr(lf_brain_decide(&f->facts, &f->judgments, &f->goal, &f->memory, &f->action), !=, "magicka");
}

/* the story in Privateer's Hold: out of it, unless a quest's work lies
 * there (S0000013, the parchment in the Hold) */
static void
test_hold_work(
	Fx            *f,
	gconstpointer  data
){
	LfBrainQuest *q;

	(void)data;
	set_goal(f, "mainquest");
	f->facts.level = 12;
	f->facts.gold = 5000;
	f->facts.location = g_strdup("Privateer's Hold");
	f->facts.space = LF_SPACE_DUNGEON;
	q = add_quest(f, 13, "S0000013", LF_QUEST_OBJECTIVE_GO_TO, LF_QUEST_WAYPOINT_STEP_HERE);
	f->facts.focus = 13;
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_LEAVE);
	g_free(q->objective);
	q->objective = g_strdup("Find Parchment at Privateer's Hold");
	g_assert_cmpint(decide(f), !=, LF_BRAIN_ACTION_LEAVE);
}

/* Nulfaga's chapter (S0000005): Shedungent's door is high up, Levitate
 * first too */
static void
test_shedungent_levitate(
	Fx            *f,
	gconstpointer  data
){
	(void)data;
	set_goal(f, "mainquest");
	f->facts.level = 12;
	f->facts.gold = 5000;
	f->facts.levitate_price = 400;
	(void)add_quest(f, 5, "S0000005", LF_QUEST_OBJECTIVE_GO_TO, LF_QUEST_WAYPOINT_STEP_TRAVEL);
	f->facts.focus = 5;
	f->facts.space = LF_SPACE_INTERIOR;
	f->facts.in_mages_hall = TRUE;
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_BUY_SPELL);
	g_assert_cmpstr(f->action.target, ==, "Levitate");
	f->facts.has_levitate = TRUE;
	g_assert_cmpint(decide(f), !=, LF_BRAIN_ACTION_BUY_SPELL);
}

/* Morgiah's letter (S0000004): Scourg Barrow's shaft is flown back up */
static void
test_scourg_levitate(
	Fx            *f,
	gconstpointer  data
){
	(void)data;
	set_goal(f, "mainquest");
	f->facts.level = 12;
	f->facts.gold = 5000;
	f->facts.levitate_price = 400;
	(void)add_quest(f, 4, "S0000004", LF_QUEST_OBJECTIVE_DELIVER, LF_QUEST_WAYPOINT_STEP_TRAVEL);
	f->facts.focus = 4;
	f->facts.space = LF_SPACE_INTERIOR;
	f->facts.in_mages_hall = TRUE;
	g_assert_true(lf_brain_needs_levitate(&f->facts));
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_BUY_SPELL);
	/* the unicorn horn hunted in Shedungent (S0000003) needs it too */
	{
		LfBrainFacts horn;

		memset(&horn, 0, sizeof(horn));
		horn.n_quests = 1;
		horn.quests[0].quest = (gchar *)"S0000003";
		g_assert_true(lf_brain_needs_levitate(&horn));
	}

	/* given by night in Castle Wayrest, whose town has a Mages Guild: out
	 * to the streets for its hours, not on to the barrow (a run went on
	 * to Scourg Barrow, then to Daggerfall's hall, and the clock ran out) */
	f->facts.in_mages_hall = FALSE;
	f->facts.has_mages_hall = TRUE;
	f->facts.night = TRUE;
	f->facts.hour = 5;
	f->facts.space = LF_SPACE_DUNGEON;
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_LEAVE);
	/* in a tavern by night: the hall's hours waited for there, not out
	 * and back in (651 times) */
	f->facts.space = LF_SPACE_INTERIOR;
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_WAIT);
	f->facts.space = LF_SPACE_DUNGEON;
	/* ... and with no hall in the town by night, the chapter goes on */
	f->facts.has_mages_hall = FALSE;
	g_assert_cmpint(decide(f), !=, LF_BRAIN_ACTION_LEAVE);
}

/* pursued in the streets: the guards are stood for, then, when they do
 * not come, the town is walked out of (its way turning each time) */
static void
test_pursuit_out_of_town(
	Fx            *f,
	gconstpointer  data
){
	(void)data;
	set_goal(f, "mainquest");
	g_free(f->facts.location);
	f->facts.location = g_strdup("Wayrest");
	f->facts.space = LF_SPACE_EXTERIOR;
	f->facts.in_town = TRUE;
	f->facts.pursued = TRUE;
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_WAIT);
	g_assert_cmpstr(f->action.target, ==, "stand");
	f->memory.pursuit_stands = LF_BRAIN_PURSUIT_STANDS;
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_WAIT);
	g_assert_cmpstr(f->action.target, ==, "out-of-town");
	g_assert_cmpint(f->action.number, ==, 0);
	f->memory.out_of_town = 5;
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_WAIT);
	g_assert_cmpint(f->action.number, ==, 1);
}

/* a werebeast's bite on the story's goal: a temple's cure by day */
static void
test_disease_cure(
	Fx            *f,
	gconstpointer  data
){
	(void)data;
	set_goal(f, "mainquest");
	f->facts.level = 12;
	f->facts.gold = 1000;
	f->facts.diseases = 1;
	f->facts.space = LF_SPACE_EXTERIOR;
	f->facts.has_temple = TRUE;
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_ENTER);
	g_assert_cmpstr(f->action.target, ==, "@temple");
	f->facts.space = LF_SPACE_INTERIOR;
	f->facts.in_temple = TRUE;
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_CURE);
	/* refused today (its price): not asked again today */
	f->memory.cure_refused_day = f->facts.day;
	g_assert_cmpint(decide(f), !=, LF_BRAIN_ACTION_CURE);
	/* nor walked back into from the streets that day */
	f->facts.space = LF_SPACE_EXTERIOR;
	f->facts.in_temple = FALSE;
	(void)decide(f);
	g_assert_cmpstr(f->action.target, !=, "@temple");
	f->facts.space = LF_SPACE_INTERIOR;
	f->facts.in_temple = TRUE;
	f->memory.cure_refused_day = -1;
	/* the purse short of the price: not now */
	f->facts.gold = LF_BRAIN_CURE_PRICE - 1;
	g_assert_cmpint(decide(f), !=, LF_BRAIN_ACTION_CURE);
	/* set out yesterday and not cured: the goal goes on today */
	f->facts.gold = 1000;
	f->facts.in_temple = FALSE;
	f->facts.space = LF_SPACE_EXTERIOR;
	f->memory.cure_day = f->facts.day;
	/* one day out: the next day tries again */
	f->memory.cure_tries = 1;
	f->facts.day += 1;
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_ENTER);
	/* three days out: two days to the goal */
	f->memory.cure_tries = LF_BRAIN_CURE_TRIES;
	g_assert_cmpint(decide(f), !=, LF_BRAIN_ACTION_ENTER);
	f->facts.day += 1;
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_ENTER);
	f->memory.cure_day = -1;
	f->memory.cure_tries = 0;
	/* by night in a town with a temple: the morning is waited for */
	f->facts.night = TRUE;
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_ENTER);
	g_assert_cmpstr(f->action.target, ==, "@tavern");
	f->facts.night = FALSE;
	/* a guild's goal keeps its run's clock */
	set_goal(f, "guild:The Fighters Guild");
	g_assert_cmpint(decide(f), !=, LF_BRAIN_ACTION_CURE);
}

/* a foe the weapon cannot hurt (a wraith: silver): a better weapon by day */
/* M24: in a dungeon whose object sets a global a running quest waits on
 * (Lysandus' coffin, global 43), the brain goes and uses it, ahead of
 * the quest's own step; a dying player rests first */
static void
test_global_setter(
	Fx            *f,
	gconstpointer  data
){
	(void)data;
	set_goal(f, "mainquest");
	f->facts.space = LF_SPACE_DUNGEON;
	f->facts.global_setter = 933058239687499934;
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_USE);
	g_assert_cmpint(f->action.number, ==, 933058239687499934);
	g_assert_cmpstr(lf_brain_action_kind_nick(LF_BRAIN_ACTION_USE), ==, "use");
	f->facts.health = 0.2;
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_REST);
	f->facts.health = 1.0;
	f->facts.global_setter = 0;
	g_assert_cmpint(decide(f), !=, LF_BRAIN_ACTION_USE);
}

static void
test_better_weapon(
	Fx            *f,
	gconstpointer  data
){
	(void)data;
	set_goal(f, "mainquest");
	f->facts.level = 12;
	f->facts.gold = 2000;
	f->facts.weapon_material = 0;
	f->memory.need_metal = 2;
	f->facts.space = LF_SPACE_EXTERIOR;
	f->facts.has_weapon_shop = TRUE;
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_ENTER);
	g_assert_cmpstr(f->action.target, ==, "@weapons");
	f->facts.space = LF_SPACE_INTERIOR;
	f->facts.in_shop = TRUE;
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_BUY_WEAPON);
	g_assert_cmpint(f->action.number, ==, 2);
	/* refused for its weight: the loot sold here first */
	f->facts.in_store = TRUE;
	f->facts.loot_value = 500;
	g_hash_table_replace(f->memory.bare_tries, g_strdup("weapon-heavy"), GUINT_TO_POINTER(1));
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_SELL);
	/* ... out in the streets: the store, not the weapon shop's door */
	f->facts.in_store = FALSE;
	f->facts.in_shop = FALSE;
	f->facts.space = LF_SPACE_EXTERIOR;
	f->facts.in_town = TRUE;
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_ENTER);
	g_assert_cmpstr(f->action.target, ==, "@store");
	f->facts.space = LF_SPACE_INTERIOR;
	f->facts.in_shop = TRUE;
	f->facts.in_store = TRUE;
	/* ... sold today: the purchase again */
	f->memory.sold_day = f->facts.day;
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_BUY_WEAPON);
	/* ... a heavy purse (gold weighs): the gold past the keep into the
	 * bank first, then the purchase */
	f->facts.gold = 13785;
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_LEAVE);
	f->facts.in_shop = FALSE;
	f->facts.in_store = FALSE;
	f->facts.in_bank = TRUE;
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_DEPOSIT);
	g_assert_cmpint(f->action.number, ==, 13785 - LF_BRAIN_PURSE_KEEP);
	f->facts.in_bank = FALSE;
	f->facts.in_shop = TRUE;
	f->facts.in_store = TRUE;
	f->facts.gold = 2000;
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_BUY_WEAPON);
	g_hash_table_remove(f->memory.bare_tries, "weapon-heavy");
	f->memory.sold_day = -1;
	f->facts.in_store = FALSE;
	/* tried today: not again */
	f->memory.weapon_day = f->facts.day;
	g_assert_cmpint(decide(f), !=, LF_BRAIN_ACTION_BUY_WEAPON);
	f->memory.weapon_day = -1;
	/* the purse short, or the weapon good enough: nothing */
	f->facts.gold = LF_BRAIN_WEAPON_GOLD - 1;
	g_assert_cmpint(decide(f), !=, LF_BRAIN_ACTION_BUY_WEAPON);
	f->facts.gold = 2000;
	f->facts.weapon_material = 2;
	g_assert_cmpint(decide(f), !=, LF_BRAIN_ACTION_BUY_WEAPON);
	/* Sentinel's shops had none of the metal: Daggerfall's next, then
	 * Wayrest's */
	f->facts.weapon_material = 0;
	f->facts.in_shop = FALSE;
	f->facts.space = LF_SPACE_EXTERIOR;
	f->facts.in_town = TRUE;
	g_free(f->facts.location);
	f->facts.location = g_strdup("Sentinel");
	g_hash_table_replace(f->memory.bare_tries, g_strdup("weaponless:Sentinel"), GUINT_TO_POINTER(1));
	/* (only while a chapter's foe waits: none, no errand far off) */
	g_assert_cmpstr(lf_brain_decide(&f->facts, &f->judgments, &f->goal, &f->memory, &f->action), !=, "weapon");
	(void)add_quest(f, 21, "S0000021", LF_QUEST_OBJECTIVE_DEFEAT, LF_QUEST_WAYPOINT_STEP_TRAVEL);
	g_assert_cmpstr(lf_brain_decide(&f->facts, &f->judgments, &f->goal, &f->memory, &f->action), ==, "weapon");
	g_assert_cmpint(f->action.kind, ==, LF_BRAIN_ACTION_TRAVEL);
	g_assert_cmpstr(f->action.target, ==, "Daggerfall");
	g_hash_table_replace(f->memory.bare_tries, g_strdup("weaponless:Daggerfall"), GUINT_TO_POINTER(1));
	g_assert_cmpstr(lf_brain_decide(&f->facts, &f->judgments, &f->goal, &f->memory, &f->action), ==, "weapon");
	g_assert_cmpstr(f->action.target, ==, "Wayrest");
	/* in Wayrest at dusk, its shops not tried: the morning there */
	g_free(f->facts.location);
	f->facts.location = g_strdup("Wayrest");
	f->facts.night = TRUE;
	f->facts.hour = 20;
	g_assert_cmpstr(lf_brain_decide(&f->facts, &f->judgments, &f->goal, &f->memory, &f->action), ==, "weapon");
	/* ... not in a town whose shops were tried */
	g_hash_table_replace(f->memory.bare_tries, g_strdup("weaponless:Wayrest"), GUINT_TO_POINTER(1));
	g_assert_cmpstr(lf_brain_decide(&f->facts, &f->judgments, &f->goal, &f->memory, &f->action), !=, "weapon");
}

/* a story chapter running (S0000001) is played before S0000999's courts */
static void
test_story_chapter_first(
	Fx            *f,
	gconstpointer  data
){
	(void)data;
	set_goal(f, "mainquest");
	f->facts.level = 12;
	(void)add_quest(f, 4, "S0000999", LF_QUEST_OBJECTIVE_TALK_TO, LF_QUEST_WAYPOINT_STEP_TRAVEL);
	(void)add_quest(f, 25, "S0000001", LF_QUEST_OBJECTIVE_GET_ITEM, LF_QUEST_WAYPOINT_STEP_TRAVEL);
	f->facts.focus = 4;
	/* the chapter is taken up first */
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_FOCUS);
	g_assert_cmpint(f->action.number, ==, 25);
	f->facts.focus = 25;
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_FOLLOW);
}

/* a chapter with a fresh objective before the level work's running run
 * (S0000002, Helseth's courier, while a Fighters Guild run went on) */
/* a chapter's foe the fights could not beat (stalled on twice) below
 * level 9: the level work first, then the chapter again at level 9 (a
 * run fought the Lich of the King of Worms' chapter at level 7, 545 times) */
static void
test_chapter_foe_out_of_level(
	Fx            *f,
	gconstpointer  data
){
	LfBrainQuest *chapter;

	(void)data;
	set_goal(f, "mainquest");
	f->facts.level = 7;
	chapter = add_quest(f, 25, "S0000007", LF_QUEST_OBJECTIVE_DEFEAT, LF_QUEST_WAYPOINT_STEP_TARGET);
	g_free(chapter->objective);
	chapter->objective = g_strdup("Defeat Lich at Sentinel");
	f->facts.focus = 25;
	g_assert_cmpstr(lf_brain_decide(&f->facts, &f->judgments, &f->goal, &f->memory, &f->action), ==, "quest");
	g_hash_table_replace(f->memory.bare_tries, g_strdup("stall:Defeat Lich at Sentinel"),
	                     GUINT_TO_POINTER(LF_BRAIN_STALLS_SWITCH));
	g_assert_cmpstr(lf_brain_decide(&f->facts, &f->judgments, &f->goal, &f->memory, &f->action), !=, "quest");
	/* the list of the courts, its last court met and waited for (its
	 * stalls stay, its tries are cleared by the waits): the level work */
	{
		LfBrainQuest *courts = add_quest(f, 4, "S0000999", LF_QUEST_OBJECTIVE_TALK_TO, LF_QUEST_WAYPOINT_STEP_TARGET);
		const gchar *stage;

		g_free(courts->objective);
		courts->objective = g_strdup("Speak with Prince Lhotun at Sentinel");
		chapter->has_objective = FALSE;
		f->facts.focus = 4;
		g_assert_cmpstr(lf_brain_decide(&f->facts, &f->judgments, &f->goal, &f->memory, &f->action), ==, "quest");
		g_hash_table_replace(f->memory.bare_tries, g_strdup("stall@7:Speak with Prince Lhotun at Sentinel"),
		                     GUINT_TO_POINTER(LF_BRAIN_STALLS_SWITCH));
		stage = lf_brain_decide(&f->facts, &f->judgments, &f->goal, &f->memory, &f->action);
		g_assert_cmpstr(stage, !=, "quest");
		/* a level on: the court again */
		f->facts.level = 8;
		g_assert_cmpstr(lf_brain_decide(&f->facts, &f->judgments, &f->goal, &f->memory, &f->action), ==, "quest");
		/* stalled at level 9 too: the level work (any level) */
		f->facts.level = 9;
		g_hash_table_replace(f->memory.bare_tries, g_strdup("stall@9:Speak with Prince Lhotun at Sentinel"),
		                     GUINT_TO_POINTER(LF_BRAIN_STALLS_SWITCH));
		g_assert_cmpstr(lf_brain_decide(&f->facts, &f->judgments, &f->goal, &f->memory, &f->action), !=, "quest");
		g_hash_table_remove(f->memory.bare_tries, "stall@9:Speak with Prince Lhotun at Sentinel");
		f->facts.level = 7;
		chapter->has_objective = TRUE;
		f->facts.focus = 25;
	}
	/* at level 9: the chapter again */
	f->facts.level = 9;
	g_assert_cmpstr(lf_brain_decide(&f->facts, &f->judgments, &f->goal, &f->memory, &f->action), ==, "quest");
	/* ... but its foe wants a better metal than the weapon in hand and
	 * the purse is short: the gold first, a loan in town by day */
	f->memory.need_metal = 5;
	f->facts.weapon_material = 3;
	f->facts.gold = 100;
	f->facts.loan = 0;
	f->facts.space = LF_SPACE_EXTERIOR;
	f->facts.in_town = TRUE;
	f->facts.night = FALSE;
	g_assert_cmpstr(lf_brain_decide(&f->facts, &f->judgments, &f->goal, &f->memory, &f->action), ==, "borrow");
	/* with the gold: the chapter (weapon_stages() shops on its own rules) */
	f->facts.gold = LF_BRAIN_STORY_WEAPON_GOLD;
	g_assert_cmpstr(lf_brain_decide(&f->facts, &f->judgments, &f->goal, &f->memory, &f->action), !=, "borrow");
}

static void
test_chapter_before_level_work(
	Fx            *f,
	gconstpointer  data
){
	LfBrainQuest *chapter;

	(void)data;
	set_goal(f, "mainquest");
	f->facts.level = 5;
	(void)add_quest(f, 4, "S0000999", LF_QUEST_OBJECTIVE_TALK_TO, LF_QUEST_WAYPOINT_STEP_TRAVEL);
	(void)add_quest(f, 30, "M0B30Y08", LF_QUEST_OBJECTIVE_GO_TO, LF_QUEST_WAYPOINT_STEP_TRAVEL);
	chapter = add_quest(f, 25, "S0000002", LF_QUEST_OBJECTIVE_DELIVER, LF_QUEST_WAYPOINT_STEP_TRAVEL);
	f->facts.goal_uid = 30;
	f->facts.goal_status = 1;
	f->facts.focus = 25;
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_FOLLOW);
	g_assert_cmpint(f->action.number, ==, 25);
	/* its delivery, the item not in the pack, stalled on twice at this
	 * level (Medora mute until Gortwog's clocks ran): the run first */
	{
		g_autofree gchar *key = g_strdup_printf("stall@%d:%s", f->facts.level, chapter->objective);

		g_hash_table_replace(f->memory.bare_tries, g_strdup(key), GUINT_TO_POINTER(LF_BRAIN_STALLS_SWITCH));
		(void)decide(f);
		g_assert_cmpint(f->action.number, !=, 25);
		g_hash_table_remove(f->memory.bare_tries, key);
	}
	/* a chapter that waits for a level ("Queen Akorithi awaits", "Reach
	 * level 7"): the level work's run first */
	chapter->objs[chapter->n_objs].kind = LF_QUEST_OBJECTIVE_CLEAR_LEVEL;
	chapter->objs[chapter->n_objs].total = 7;
	chapter->n_objs++;
	(void)decide(f);
	g_assert_cmpint(f->action.number, !=, 25);
	/* an open chapter tried out, no level work running: time passes
	 * where the player is (Helseth's "meet me tomorrow"), no trip to the
	 * guild's town */
	chapter->n_objs--;
	f->facts.goal_uid = 0;
	f->facts.goal_status = 0;
	g_hash_table_replace(f->memory.tries, g_strdup_printf("25:S.01:%d", (gint)LF_QUEST_OBJECTIVE_DELIVER),
	                     GUINT_TO_POINTER(LF_BRAIN_OBJECTIVE_TRIES));
	g_assert_cmpint(decide(f), ==, LF_BRAIN_ACTION_WAIT);
	/* tried out with a guild run going, the delivery's item in the pack:
	 * the chapter still */
	f->facts.goal_uid = 30;
	f->facts.goal_status = 1;
	chapter->carried = TRUE;
	g_assert_cmpstr(lf_brain_decide(&f->facts, &f->judgments, &f->goal, &f->memory, &f->action), ==, "quest");
	/* the item of another of its deliveries (the objective played is
	 * still the meeting): the chapter too */
	chapter->carried = FALSE;
	chapter->holds_item = TRUE;
	g_assert_cmpstr(lf_brain_decide(&f->facts, &f->judgments, &f->goal, &f->memory, &f->action), ==, "quest");
	/* ... with a later step waiting for a level */
	chapter->objs[chapter->n_objs].kind = LF_QUEST_OBJECTIVE_CLEAR_LEVEL;
	chapter->objs[chapter->n_objs].total = 9;
	chapter->n_objs++;
	g_assert_cmpstr(lf_brain_decide(&f->facts, &f->judgments, &f->goal, &f->memory, &f->action), ==, "quest");
	/* ... but the delivery stalled on twice at this level: its person
	 * waits for the level too (Medora and the Lich dust), the run first */
	{
		g_autofree gchar *key = g_strdup_printf("stall@%d:%s", f->facts.level, chapter->objective);

		g_hash_table_replace(f->memory.bare_tries, g_strdup(key), GUINT_TO_POINTER(LF_BRAIN_STALLS_SWITCH));
		g_assert_cmpstr(lf_brain_decide(&f->facts, &f->judgments, &f->goal, &f->memory, &f->action), !=, "quest");
		g_hash_table_remove(f->memory.bare_tries, key);
	}
	/* nothing in hand, tried out, the guild run going: the run first;
	 * that run given up (the story's level work: stalled three times,
	 * LF_BRAIN_STALLS_ABANDON_WORK): the chapter again */
	chapter->holds_item = FALSE;
	chapter->n_objs--;
	g_assert_cmpstr(lf_brain_decide(&f->facts, &f->judgments, &f->goal, &f->memory, &f->action), !=, "quest");
	g_free(f->facts.quests[1].objective);
	f->facts.quests[1].objective = g_strdup("Go to the lair");
	g_hash_table_replace(f->memory.bare_tries, g_strdup("stall:Go to the lair"),
	                     GUINT_TO_POINTER(LF_BRAIN_STALLS_ABANDON_WORK - 1));
	g_assert_cmpstr(lf_brain_decide(&f->facts, &f->judgments, &f->goal, &f->memory, &f->action), !=, "quest");
	g_hash_table_replace(f->memory.bare_tries, g_strdup("stall:Go to the lair"),
	                     GUINT_TO_POINTER(LF_BRAIN_STALLS_ABANDON_WORK));
	g_assert_cmpstr(lf_brain_decide(&f->facts, &f->judgments, &f->goal, &f->memory, &f->action), ==, "quest");
}

/* =========================================================================
 * The objective to play next
 * ========================================================================= */

static void
add_objective(
	LfBrainQuest         *quest,
	LfQuestObjectiveKind  kind,
	const gchar          *text,
	const gchar          *target,
	gboolean              sited
){
	LfBrainObjective *objective = &quest->objs[quest->n_objs++];

	objective->kind = kind;
	g_strlcpy(objective->text, text, sizeof objective->text);
	g_strlcpy(objective->target, target, sizeof objective->target);
	objective->sited = sited;
}

static void
test_pick_objective(void)
{
	LfBrainQuest quest;

	memset(&quest, 0, sizeof quest);
	add_objective(&quest, LF_QUEST_OBJECTIVE_TALK_TO, "Speak with Agrywyr Gaerhart", "Agrywyr Gaerhart", TRUE);
	add_objective(&quest, LF_QUEST_OBJECTIVE_DEFEAT, "Defeat Werewolf", "Werewolf", FALSE);
	/* the foe has no site yet: the questor is all there is */
	g_assert_cmpint(lf_brain_pick_objective(&quest, NULL, "Agrywyr Gaerhart"), ==, 0);
	/* with a site, the work before the return to the questor */
	quest.objs[1].sited = TRUE;
	g_assert_cmpint(lf_brain_pick_objective(&quest, NULL, "Agrywyr Gaerhart"), ==, 1);
	/* the model's pick of a lesser kind (the talk before the foe) does
	 * not win: the foe first */
	g_assert_cmpint(lf_brain_pick_objective(&quest, "Speak with Agrywyr Gaerhart", "Agrywyr Gaerhart"), ==, 1);
	g_assert_cmpint(lf_brain_pick_objective(&quest, "Something gone", "Agrywyr Gaerhart"), ==, 1);
	/* among objectives of the best kind, the model's pick wins */
	add_objective(&quest, LF_QUEST_OBJECTIVE_DEFEAT, "Defeat Wereboar", "Wereboar", TRUE);
	g_assert_cmpint(lf_brain_pick_objective(&quest, "Defeat Wereboar", "Agrywyr Gaerhart"), ==, 2);
	quest.n_objs--;
	/* an item before another person, a person before a delivery */
	add_objective(&quest, LF_QUEST_OBJECTIVE_GET_ITEM, "Get the Ring", "Ring", TRUE);
	quest.objs[1].sited = FALSE;
	g_assert_cmpint(lf_brain_pick_objective(&quest, NULL, "Agrywyr Gaerhart"), ==, 2);
	/* nothing with a site: none */
	quest.objs[0].sited = FALSE;
	quest.objs[2].sited = FALSE;
	g_assert_cmpint(lf_brain_pick_objective(&quest, NULL, NULL), ==, -1);
	/* deliveries to two people: the one the journal names first */
	memset(&quest, 0, sizeof quest);
	quest.journal = (gchar *)"Prince Lhotun of Sentinel has asked me to find his brother; Queen Akorithi is his mother.";
	add_objective(&quest, LF_QUEST_OBJECTIVE_DELIVER, "Bring Parchment to Queen Akorithi", "Queen Akorithi", TRUE);
	add_objective(&quest, LF_QUEST_OBJECTIVE_DELIVER, "Bring Parchment to Prince Lhotun", "Prince Lhotun", TRUE);
	g_assert_cmpint(lf_brain_pick_objective(&quest, "Bring Parchment to Queen Akorithi", NULL), ==, 1);
	/* no questor known (a chapter): the person the title starts with gave
	 * it, the delivery before the return to them (Elysana's robe for
	 * Lord Castellian) */
	memset(&quest, 0, sizeof quest);
	quest.title = (gchar *)"Princess Elysana has asked me to bring...";
	add_objective(&quest, LF_QUEST_OBJECTIVE_TALK_TO, "Speak with Princess Elysana", "Princess Elysana", TRUE);
	add_objective(&quest, LF_QUEST_OBJECTIVE_DELIVER, "Bring Formal cloak to Lord Castellian", "Lord Castellian", TRUE);
	g_assert_cmpint(lf_brain_pick_objective(&quest, NULL, NULL), ==, 1);
	/* deliveries whose item is not carried yet, a talk open: the talk,
	 * whatever the pick (Helseth's "meet me tomorrow" before the parchment
	 * he had not given) */
	memset(&quest, 0, sizeof quest);
	add_objective(&quest, LF_QUEST_OBJECTIVE_TALK_TO, "Speak with Prince Helseth", "Prince Helseth", TRUE);
	add_objective(&quest, LF_QUEST_OBJECTIVE_DELIVER, "Bring Parchment to Prince Helseth", "Prince Helseth", TRUE);
	quest.objs[1].undone = TRUE;
	g_assert_cmpint(lf_brain_pick_objective(&quest, "Bring Parchment to Prince Helseth", NULL), ==, 0);
	/* only such a delivery: it all the same */
	quest.objs[0].sited = FALSE;
	g_assert_cmpint(lf_brain_pick_objective(&quest, NULL, NULL), ==, 1);
	/* one delivery of the item made, the others are choices not taken:
	 * never picked, the pick nothing at all (S0000015's diary went on
	 * from Barenziah to Aubk-i, and the chapter ended without the curse
	 * lifted) */
	memset(&quest, 0, sizeof quest);
	add_objective(&quest, LF_QUEST_OBJECTIVE_DELIVER, "Bring Parchment to Medora", "Medora", TRUE);
	add_objective(&quest, LF_QUEST_OBJECTIVE_DELIVER, "Bring Parchment to Queen Aubk-i", "Queen Aubk-i", TRUE);
	g_assert_cmpint(lf_brain_pick_objective(&quest, "Bring Parchment to Queen Aubk-i", NULL), ==, 1);
	quest.objs[0].taken = TRUE;
	quest.objs[1].taken = TRUE;
	g_assert_cmpint(lf_brain_pick_objective(&quest, "Bring Parchment to Queen Aubk-i", NULL), ==, -1);
}

/* =========================================================================
 * Replay
 * ========================================================================= */

typedef struct {
	GMainLoop    *loop;
	LrgJudgments *answer;
	GError       *error;
} Wait;

static void
on_decided(
	GObject      *source,
	GAsyncResult *result,
	gpointer      user_data
){
	Wait *wait = user_data;

	wait->answer = lrg_decider_decide_finish(LRG_DECIDER(source), result, &wait->error);
	g_main_loop_quit(wait->loop);
}

static LrgJudgments *
decide_now(
	LrgDecider          *decider,
	LrgDecisionRequest  *request,
	GError             **error
){
	Wait wait = { NULL, NULL, NULL };

	wait.loop = g_main_loop_new(NULL, FALSE);
	lrg_decider_decide_async(decider, request, NULL, on_decided, &wait);
	g_main_loop_run(wait.loop);
	g_main_loop_unref(wait.loop);
	if (wait.error != NULL)
		g_propagate_error(error, wait.error);
	return wait.answer;
}

static void
test_replay(void)
{
	g_autoptr(LrgDecisionRequest) request = NULL;
	g_autoptr(LrgDecisionRequest) other = NULL;
	g_autoptr(LrgJudgments) answer = NULL;
	g_autoptr(LrgJudgments) none = NULL;
	g_autoptr(GObject) decider = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *request_json = NULL;
	g_autofree gchar *line = NULL;
	g_autofree gchar *dir = NULL;
	g_autofree gchar *path = NULL;

	/* a journal of one question and its answer, as libregnum writes it */
	request = lrg_decision_request_new();
	lrg_decision_request_set_state_text(request, "a quest asks: will you help?");
	g_assert_true(lrg_decision_request_add_noul(request, "yes", "Answer yes?", NULL, NULL, NULL));
	request_json = lrg_decision_request_dup_json(request, "jev-latest");
	line = g_strdup_printf("{\"time\":\"2026-10-27T00:00:00Z\",\"topic\":\"prompt\",\"provider\":\"typesafe\","
	                       "\"model\":\"jev-1.14.0\",\"elapsed_ms\":200,\"cached\":false,\"request\":%s,"
	                       "\"response\":{\"model\":\"jev-1.14.0\",\"answers\":{\"yes\":{\"type\":\"noul\","
	                       "\"noul\":0.875}}}}\n", request_json);
	dir = g_dir_make_tmp("lf-brain-XXXXXX", &error);
	g_assert_no_error(error);
	path = g_build_filename(dir, "journal.jsonl", NULL);
	g_assert_true(g_file_set_contents(path, line, -1, &error));

	decider = lf_brain_replay_decider_new(path, &error);
	g_assert_no_error(error);
	g_assert_nonnull(decider);
	g_assert_cmpstr(lrg_decider_get_provider(LRG_DECIDER(decider)), ==, "scripted");

	/* the same request: the journal's answer (the model's name aside) */
	answer = decide_now(LRG_DECIDER(decider), request, &error);
	g_assert_no_error(error);
	g_assert_nonnull(answer);
	g_assert_cmpfloat_with_epsilon(lrg_judgments_get_noul(answer, "yes"), 0.875, 1e-9);

	/* another request: the replay went another way */
	other = lrg_decision_request_new();
	lrg_decision_request_set_state_text(other, "something else");
	g_assert_true(lrg_decision_request_add_noul(other, "yes", "Answer yes?", NULL, NULL, NULL));
	none = decide_now(LRG_DECIDER(decider), other, &error);
	g_assert_null(none);
	g_assert_nonnull(error);
	g_clear_error(&error);

	/* an empty journal answers nothing */
	g_assert_true(g_file_set_contents(path, "\n", -1, NULL));
	g_assert_null(lf_brain_replay_decider_new(path, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);

	g_unlink(path);
	g_rmdir(dir);
}

int
main(
	int    argc,
	char **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/brain/goal-parse", test_goal_parse);
	g_test_add("/brain/character-first", Fx, NULL, fx_setup, test_character_first, fx_teardown);
	g_test_add("/brain/death-reloads", Fx, NULL, fx_setup, test_death_reloads, fx_teardown);
	g_test_add("/brain/prompt-answers", Fx, NULL, fx_setup, test_prompt_answers, fx_teardown);
	g_test_add("/brain/fight-flee-loot-rest", Fx, NULL, fx_setup, test_fight_flee_loot_rest, fx_teardown);
	g_test_add("/brain/letters-read", Fx, NULL, fx_setup, test_letters_read, fx_teardown);
	g_test_add("/brain/guild-stages", Fx, NULL, fx_setup, test_guild_stages, fx_teardown);
	g_test_add("/brain/tavern-wait-ends", Fx, NULL, fx_setup, test_tavern_wait_ends, fx_teardown);
	g_test_add("/brain/weapon-in-hand", Fx, NULL, fx_setup, test_weapon_in_hand, fx_teardown);
	g_test_add("/brain/unstick-by-trip", Fx, NULL, fx_setup, test_unstick_by_trip, fx_teardown);
	g_test_add("/brain/fail-streak-waits", Fx, NULL, fx_setup, test_fail_streak_waits, fx_teardown);
	g_test_add("/brain/trapped-reloads", Fx, NULL, fx_setup, test_trapped_reloads, fx_teardown);
	g_test_add("/brain/recall-out", Fx, NULL, fx_setup, test_recall_out, fx_teardown);
	g_test_add("/brain/recall-shadowed", Fx, NULL, fx_setup, test_recall_shadowed, fx_teardown);
	g_test_add("/brain/stall-wait-by-day", Fx, NULL, fx_setup, test_stall_wait_by_day, fx_teardown);
	g_test_add("/brain/no-path-inside", Fx, NULL, fx_setup, test_no_path_inside, fx_teardown);
	g_test_add("/brain/cure-poison", Fx, NULL, fx_setup, test_cure_poison, fx_teardown);
	g_test_add("/brain/recall-bought", Fx, NULL, fx_setup, test_recall_bought, fx_teardown);
	g_test_add("/brain/walled-in-vampire", Fx, NULL, fx_setup, test_walled_in_vampire, fx_teardown);
	g_test_add("/brain/stalled-run-leaves", Fx, NULL, fx_setup, test_stalled_run_leaves, fx_teardown);
	g_test_add("/brain/level-lessons", Fx, NULL, fx_setup, test_level_lessons, fx_teardown);
	g_test_add("/brain/initiation-crimes", Fx, NULL, fx_setup, test_initiation_crimes, fx_teardown);
	g_test_add("/brain/quest-objectives", Fx, NULL, fx_setup, test_quest_objectives, fx_teardown);
	g_test_add("/brain/opening-news", Fx, NULL, fx_setup, test_opening_news, fx_teardown);
	g_test_add("/brain/endings", Fx, NULL, fx_setup, test_endings, fx_teardown);
	g_test_add("/brain/crux-levitate", Fx, NULL, fx_setup, test_crux_levitate, fx_teardown);
	g_test_add("/brain/shedungent-levitate", Fx, NULL, fx_setup, test_shedungent_levitate, fx_teardown);
	g_test_add("/brain/scourg-levitate", Fx, NULL, fx_setup, test_scourg_levitate, fx_teardown);
	g_test_add("/brain/pursuit-out-of-town", Fx, NULL, fx_setup, test_pursuit_out_of_town, fx_teardown);
	g_test_add("/brain/hold-work", Fx, NULL, fx_setup, test_hold_work, fx_teardown);
	g_test_add("/brain/level-work-here", Fx, NULL, fx_setup, test_level_work_here, fx_teardown);
	g_test_add("/brain/beast-and-walled-in", Fx, NULL, fx_setup, test_beast_and_walled_in, fx_teardown);
	g_test_add("/brain/disease-cure", Fx, NULL, fx_setup, test_disease_cure, fx_teardown);
	g_test_add("/brain/better-weapon", Fx, NULL, fx_setup, test_better_weapon, fx_teardown);
	g_test_add("/brain/global-setter", Fx, NULL, fx_setup, test_global_setter, fx_teardown);
	g_test_add("/brain/story-chapter-first", Fx, NULL, fx_setup, test_story_chapter_first, fx_teardown);
	g_test_add("/brain/chapter-before-level-work", Fx, NULL, fx_setup, test_chapter_before_level_work, fx_teardown);
	g_test_add("/brain/chapter-foe-out-of-level", Fx, NULL, fx_setup, test_chapter_foe_out_of_level, fx_teardown);
	g_test_add_func("/brain/pick-objective", test_pick_objective);
	g_test_add_func("/brain/replay", test_replay);
	return g_test_run();
}
