/*
 * test-m7-integration.c - the engine rules the M7 integration added
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hermetic: invented QBN records (fixtures/lf-test-qbn.c), invented
 * items, the synthetic session world (fixtures/lf-test-session.c).
 *
 *   /m7-integration/qbn/scratch-states    a state redefined after a read
 *                                         is a task of its own ("lvlv2")
 *   /m7-integration/qbn/negated-owners    "not state" owners: persist-until
 *                                         and clearing tasks
 *   /m7-integration/qbn/individual        Person group -8 is an
 *                                         individual at home
 *   /m7-integration/qbn/errata            S0000015's global 1 records
 *                                         move to "S.13"
 *   /m7-integration/items/stacking        quest items never stack; names
 *                                         part stacks
 *   /m7-integration/guilds/crime-tally    thefts and murders, the letter,
 *                                         the invitation sent once, saves
 *   /m7-integration/cinematics/order      an ending's video after its
 *                                         round's quest videos
 */

#include <librefall.h>

#include <string.h>

#include "fixtures/lf-test-items.h"
#include "fixtures/lf-test-qbn.h"
#include "fixtures/lf-test-session.h"

/* the quest built from the semantics fixture under @name */
static LfQuest *
semantics_quest(const gchar *name)
{
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(LfQbnFile) qbn = NULL;
	g_autoptr(GError) error = NULL;
	LfQuest *quest;

	bytes = lf_tq_qbn_semantics();
	qbn = lf_qbn_file_new_from_bytes(bytes, &error);
	g_assert_no_error(error);
	g_assert_nonnull(qbn);
	quest = lf_quest_new_from_qbn(name, qbn, NULL, &error);
	g_assert_no_error(error);
	g_assert_nonnull(quest);
	return quest;
}

/* the task named @name, asserting it exists */
static const LfQuestTask *
task_named(
	LfQuest     *quest,
	const gchar *name
){
	gint index;

	index = lf_quest_find_task(quest, name);
	g_assert_cmpint(index, >=, 0);
	return lf_quest_get_task(quest, (guint)index);
}

/* the first action of task @name */
static const LfQuestAction *
first_action(
	LfQuest     *quest,
	const gchar *name
){
	gint index;

	index = lf_quest_find_task(quest, name);
	g_assert_cmpint(index, >=, 0);
	g_assert_cmpuint(lf_quest_get_task_action_count(quest, (guint)index), >, 0);
	return lf_quest_get_task_action(quest, (guint)index, 0);
}

static void
test_scratch_states(void)
{
	g_autoptr(LfQuest) quest = NULL;
	const LfQuestAction *when;

	quest = semantics_quest("T0000001");
	/* the first definition keeps the state's own task, the second one is
	 * "S.00v2"; each "when" reads the definition before it */
	g_assert_cmpint(task_named(quest, "S.00")->kind, ==, LF_QUEST_TASK_STANDARD);
	g_assert_cmpint(task_named(quest, "S.00v2")->kind, ==, LF_QUEST_TASK_STANDARD);
	g_assert_cmpint(first_action(quest, "S.00")->op, ==, LF_QUEST_OP_LEVEL_COMPLETED);
	g_assert_cmpint(first_action(quest, "S.00v2")->op, ==, LF_QUEST_OP_LEVEL_COMPLETED);
	when = first_action(quest, "S.01");
	g_assert_cmpint(when->op, ==, LF_QUEST_OP_WHEN_TASK);
	g_assert_cmpint(when->args[0].index, ==, lf_quest_find_task(quest, "S.00"));
	when = first_action(quest, "S.02");
	g_assert_cmpint(when->op, ==, LF_QUEST_OP_WHEN_TASK);
	g_assert_cmpint(when->args[0].index, ==, lf_quest_find_task(quest, "S.00v2"));
}

static void
test_negated_owners(void)
{
	g_autoptr(LfQuest) quest = NULL;
	const LfQuestTask *until;
	gint clear;

	quest = semantics_quest("T0000001");
	/* an action owned by "not S.03" runs until S.03 is set */
	until = task_named(quest, "until.S.03");
	g_assert_cmpint(until->kind, ==, LF_QUEST_TASK_PERSIST_UNTIL);
	g_assert_cmpint(until->target, ==, lf_quest_find_task(quest, "S.03"));
	g_assert_cmpint(first_action(quest, "until.S.03")->op, ==, LF_QUEST_OP_MUTE_NPC);
	/* a condition owned by "not S.04" clears S.04 when it holds */
	clear = lf_quest_find_task(quest, "S.04.clear");
	g_assert_cmpint(clear, >=, 0);
	g_assert_cmpuint(lf_quest_get_task_action_count(quest, (guint)clear), ==, 2);
	g_assert_cmpint(lf_quest_get_task_action(quest, (guint)clear, 0)->op, ==, LF_QUEST_OP_CLICKED_NPC);
	g_assert_cmpint(lf_quest_get_task_action(quest, (guint)clear, 1)->op, ==, LF_QUEST_OP_CLEAR_TASK);
	g_assert_cmpint(lf_quest_get_task_action(quest, (guint)clear, 1)->args[0].index, ==,
	                 lf_quest_find_task(quest, "S.04"));
	/* the owners themselves hold nothing */
	g_assert_cmpuint(lf_quest_get_task_action_count(quest, (guint)lf_quest_find_task(quest, "S.03")),
	                 ==, 0);
}

static void
test_individual(void)
{
	g_autoptr(LfQuest) quest = NULL;
	const LfQuestResource *ruler;

	quest = semantics_quest("T0000001");
	ruler = lf_quest_get_resource(quest, 0);
	g_assert_cmpint(ruler->kind, ==, LF_QUEST_RESOURCE_PERSON);
	g_assert_cmpint(ruler->person_group, ==, LF_QUEST_PERSON_GROUP_FACTION);
	g_assert_cmpint(ruler->person_faction, ==, 382);
	g_assert_true(ruler->person_at_home);
}

static void
test_errata(void)
{
	g_autoptr(LfQuest) plain = NULL;
	g_autoptr(LfQuest) story = NULL;
	gint global;

	/* any other quest: the global's own task carries its records */
	plain = semantics_quest("T0000001");
	global = lf_quest_find_task(plain, "S.05");
	g_assert_cmpint(lf_quest_get_task(plain, (guint)global)->kind, ==, LF_QUEST_TASK_GLOBAL_VAR);
	g_assert_cmpuint(lf_quest_get_task_action_count(plain, (guint)global), ==, 2);
	g_assert_cmpint(lf_quest_find_task(plain, "S.13"), <, 0);

	/* S0000015: they move to "S.13", global 1 stays a plain flag */
	story = semantics_quest("S0000015");
	global = lf_quest_find_task(story, "S.05");
	g_assert_cmpint(lf_quest_get_task(story, (guint)global)->kind, ==, LF_QUEST_TASK_GLOBAL_VAR);
	g_assert_cmpuint(lf_quest_get_task_action_count(story, (guint)global), ==, 0);
	g_assert_cmpint(first_action(story, "S.13")->op, ==, LF_QUEST_OP_WHEN_TASK);
	g_assert_cmpuint(lf_quest_get_task_action_count(story, (guint)lf_quest_find_task(story, "S.13")),
	                 ==, 2);
}

/* --- items --- */

typedef struct {
	LfTsWorld  world;
	LfSession *session;
} Fixture;

static void
fixture_setup(
	Fixture       *f,
	gconstpointer  data
){
	(void)data;
	lf_ts_world_setup(&f->world);
	f->session = lf_ts_world_new_session(&f->world);
}

static void
fixture_teardown(
	Fixture       *f,
	gconstpointer  data
){
	(void)data;
	g_clear_object(&f->session);
	lf_ts_world_teardown(&f->world);
}

static void
test_stacking(void)
{
	g_autoptr(LfItemTemplateTable) templates = NULL;
	g_autoptr(LfItemCollection) items = NULL;
	g_autoptr(LfItem) a = NULL;
	g_autoptr(LfItem) b = NULL;
	g_autoptr(LfItem) c = NULL;
	g_autoptr(GVariant) state = NULL;
	g_autoptr(LfItem) back = NULL;
	g_autoptr(GError) error = NULL;

	templates = lf_ti_template_table();
	g_assert_nonnull(templates);
	/* ingredients stack (DFU IsStackable) */
	a = lf_item_new(templates, LF_ITEM_GROUP_PLANT_INGREDIENTS1, 0, &error);
	g_assert_no_error(error);
	b = lf_item_new(templates, LF_ITEM_GROUP_PLANT_INGREDIENTS1, 0, &error);
	g_assert_no_error(error);
	c = lf_item_new(templates, LF_ITEM_GROUP_PLANT_INGREDIENTS1, 0, &error);
	g_assert_no_error(error);
	g_assert_true(lf_item_is_stackable_with(a, b));

	/* a quest's item stays its own object */
	lf_item_set_quest_uid(b, 42);
	g_assert_cmpuint(lf_item_get_quest_uid(b), ==, 42);
	g_assert_false(lf_item_is_stackable_with(a, b));
	g_assert_false(lf_item_is_stackable_with(b, a));
	items = lf_item_collection_new();
	lf_item_collection_add(items, a);
	lf_item_collection_add(items, b);
	g_assert_cmpuint(lf_item_collection_get_count(items), ==, 2);

	/* the mark survives a save */
	state = lf_item_save_state(b);
	back = lf_item_new_from_state(templates, state, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(lf_item_get_quest_uid(back), ==, 42);

	/* names: equal names stack (copies of one book), others do not */
	lf_item_set_custom_name(a, "Invented Title");
	g_assert_false(lf_item_is_stackable_with(a, c));
	lf_item_set_custom_name(c, "Invented Title");
	g_assert_true(lf_item_is_stackable_with(a, c));
	lf_item_set_custom_name(c, "Another Title");
	g_assert_false(lf_item_is_stackable_with(a, c));
}

/* --- guilds --- */

static void
test_crime_tally(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(GVariant) state = NULL;
	LfGuildManager *guilds;
	LfWorld *world;
	LfWorldTime *clock;
	LfArrivalPoint arrival;
	guint32 letter;
	guint i;

	(void)data;
	guilds = lf_session_get_guilds(f->session);
	g_assert_nonnull(guilds);
	world = lf_session_get_world(f->session);
	g_assert_true(lf_world_teleport_map_pixel(world, LF_TS_TOWN_X, LF_TS_TOWN_Y, LF_ARRIVAL_ORIGIN,
	                                          &error));
	g_assert_no_error(error);
	g_assert_true(lf_world_get_arrival(world, &arrival));
	lf_session_teleport_player(f->session, arrival.position);

	/* nine thefts: no letter yet */
	g_assert_cmpint(lf_guild_manager_get_crime_tally(guilds, TRUE, &letter), ==, 0);
	for (i = 0; i < 9; i++)
		lf_guild_manager_tally_crime(guilds, f->session, TRUE, 1);
	g_assert_cmpint(lf_guild_manager_get_crime_tally(guilds, TRUE, &letter), ==, 9);
	g_assert_cmpuint(letter, ==, 0);
	/* the tenth: the letter comes in three days; no more tallying */
	lf_guild_manager_tally_crime(guilds, f->session, TRUE, 1);
	g_assert_cmpint(lf_guild_manager_get_crime_tally(guilds, TRUE, &letter), ==, 10);
	g_assert_cmpuint(letter, >, 0);
	lf_guild_manager_tally_crime(guilds, f->session, TRUE, 1);
	g_assert_cmpint(lf_guild_manager_get_crime_tally(guilds, TRUE, NULL), ==, 10);

	/* murders count five each; three of them call the Brotherhood */
	lf_guild_manager_tally_crime(guilds, f->session, FALSE, 5);
	lf_guild_manager_tally_crime(guilds, f->session, FALSE, 5);
	g_assert_cmpint(lf_guild_manager_get_crime_tally(guilds, FALSE, &letter), ==, 10);
	g_assert_cmpuint(letter, ==, 0);
	lf_guild_manager_tally_crime(guilds, f->session, FALSE, 5);
	g_assert_cmpint(lf_guild_manager_get_crime_tally(guilds, FALSE, &letter), ==, 15);
	g_assert_cmpuint(letter, >, 0);

	/* the state round-trips */
	state = lf_guild_manager_save_state(guilds);
	lf_guild_manager_reset(guilds);
	g_assert_cmpint(lf_guild_manager_get_crime_tally(guilds, TRUE, NULL), ==, 0);
	g_assert_true(lf_guild_manager_restore_state(guilds, state, &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_guild_manager_get_crime_tally(guilds, TRUE, &letter), ==, 10);
	g_assert_cmpuint(letter, >, 0);

	/* before the letter's day nothing happens; after it, outside, the
	 * invitation is sent once (the synthetic data has no initiation
	 * quest to start: the tally still marks it sent) */
	lf_guild_manager_update(guilds, f->session);
	g_assert_cmpint(lf_guild_manager_get_crime_tally(guilds, TRUE, NULL), ==, 10);
	clock = lf_session_get_world_time(f->session);
	lf_world_time_raise_time(clock, 4 * 86400.0);
	g_test_expect_message("Librefall", G_LOG_LEVEL_MESSAGE, "*invitation*");
	g_test_expect_message("Librefall", G_LOG_LEVEL_MESSAGE, "*invitation*");
	lf_guild_manager_update(guilds, f->session);
	g_test_assert_expected_messages();
	g_assert_cmpint(lf_guild_manager_get_crime_tally(guilds, TRUE, &letter), ==,
	                LF_GUILD_MANAGER_INVITE_SENT);
	g_assert_cmpuint(letter, ==, 0);
	g_assert_cmpint(lf_guild_manager_get_crime_tally(guilds, FALSE, NULL), ==,
	                LF_GUILD_MANAGER_INVITE_SENT);
	lf_guild_manager_tally_crime(guilds, f->session, TRUE, 1);
	g_assert_cmpint(lf_guild_manager_get_crime_tally(guilds, TRUE, NULL), ==,
	                LF_GUILD_MANAGER_INVITE_SENT);
}

/* --- cinematics --- */

static void
test_cinematics_order(void)
{
	g_autoptr(LfCinematics) cinematics = NULL;
	GPtrArray *history;
	guint ending;
	guint crux;

	cinematics = lf_cinematics_new(NULL);
	/* S0000016's tick: the ending's task first, then the Crux's video 3 */
	ending = lf_cinematics_request_video(cinematics, 14, LF_CINEMATIC_REASON_ENDING, "S0000016");
	crux = lf_cinematics_request_video(cinematics, 3, LF_CINEMATIC_REASON_QUEST, "S0000016");
	g_assert_cmpuint(ending, >, 0);
	g_assert_cmpuint(crux, >, 0);
	g_assert_cmpuint(lf_cinematics_get_current(cinematics), ==, crux);
	lf_cinematics_update(cinematics);
	history = lf_cinematics_get_history(cinematics);
	g_assert_cmpuint(history->len, ==, 2);
	g_assert_cmpstr(g_ptr_array_index(history, 0), ==, "ANIM0003.VID");
	g_assert_cmpstr(g_ptr_array_index(history, 1), ==, "ANIM0014.VID");

	/* a later round's quest video does not jump an ending still waiting
	 * (only the ending's own round is reordered) */
	ending = lf_cinematics_request_video(cinematics, 9, LF_CINEMATIC_REASON_ENDING, "S0000016");
	g_assert_cmpuint(lf_cinematics_get_current(cinematics), ==, ending);
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/m7-integration/qbn/scratch-states", test_scratch_states);
	g_test_add_func("/m7-integration/qbn/negated-owners", test_negated_owners);
	g_test_add_func("/m7-integration/qbn/individual", test_individual);
	g_test_add_func("/m7-integration/qbn/errata", test_errata);
	g_test_add_func("/m7-integration/items/stacking", test_stacking);
	g_test_add("/m7-integration/guilds/crime-tally", Fixture, NULL, fixture_setup, test_crime_tally,
	           fixture_teardown);
	g_test_add_func("/m7-integration/cinematics/order", test_cinematics_order);
	return g_test_run();
}
