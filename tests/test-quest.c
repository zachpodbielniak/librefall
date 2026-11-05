/*
 * test-quest.c - the quest IR, both front ends, the quest machine,
 * the quest library and the session world
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hermetic: the classic quest is the invented one of
 * tests/fixtures/lf-test-qbn.h, the Daggerfall Unity tables and quest
 * scripts are the invented ones of tests/fixtures/lf-test-quest.h, the
 * world is the scripted LfTqmWorld.  The differential test against the
 * real data lives in tests/arena2/test-arena2-quests.c.
 */

#include "fixtures/lf-test-quest.h"
#include "fixtures/lf-test-qbn.h"
#include "fixtures/lf-test-session.h"
#include "fixtures/lf-test-m3.h"
#include "quest/lf-quest-machine-private.h"

#include <glib/gstdio.h>
#include <string.h>

/* --- helpers --- */

static LfQuestMachine *
new_machine(LfTqmWorld *world)
{
	LfQuestMachine *machine;

	machine = lf_quest_machine_new(LF_QUEST_WORLD(world));
	lf_quest_machine_set_seed(machine, 42);
	lf_quest_machine_set_loader(machine, lf_tqm_loader, NULL, NULL);
	return machine;
}

static void
ticks(
	LfQuestMachine *machine,
	guint           n
){
	guint i;

	for (i = 0; i < n; i++)
		lf_quest_machine_tick(machine);
}

static guint
resource(
	LfQuest     *quest,
	const gchar *name
){
	gint index;

	index = lf_quest_find_resource(quest, name);
	if (index < 0)
		g_error("quest %s has no resource %s", lf_quest_get_name(quest), name);
	return (guint)index;
}

static guint
task(
	LfQuest     *quest,
	const gchar *name
){
	gint index;

	index = lf_quest_find_task(quest, name);
	if (index < 0)
		g_error("quest %s has no task %s", lf_quest_get_name(quest), name);
	return (guint)index;
}

/* counts a signal emission */
static void
bump(guint *counter)
{
	(*counter)++;
}

/* the ops of every action of @quest, counted */
static guint *
op_histogram(LfQuest *quest)
{
	guint *counts;
	guint i;

	counts = g_new0(guint, LF_QUEST_OP_COUNT);
	for (i = 0; i < lf_quest_get_action_count(quest); i++)
		counts[lf_quest_get_action(quest, i)->op]++;
	return counts;
}

/* --- the opcode table --- */

/*
 * Rows are in enum order with the enum's nicks; every classic opcode
 * maps to some IR opcode; there are 85 opcodes (Daggerfall Unity's 82
 * registered action classes with start/stop timer split in two, plus
 * the two classic-only opcodes).
 */
static void
test_op_table(void)
{
	g_autoptr(GEnumClass) qbn_ops = NULL;
	guint i;

	g_assert_cmpuint(LF_QUEST_OP_COUNT, ==, 85);
	for (i = 0; i < LF_QUEST_OP_COUNT; i++) {
		const LfQuestOpInfo *info;
		LfQuestOp op;
		guint p;

		info = lf_quest_op_get_info((LfQuestOp)i);
		g_assert_nonnull(info);
		g_assert_cmpuint(info->op, ==, i);
		g_assert_cmpstr(info->name, ==, lf_enum_to_nick(LF_TYPE_QUEST_OP, (gint)i));
		g_assert_true(lf_quest_op_from_name(info->name, &op));
		g_assert_cmpuint(op, ==, i);
		g_assert_cmpuint(info->n_params, <=, LF_QUEST_MAX_PARAMS);
		g_assert_true(!info->variadic || info->n_params == 1);
		g_assert_true(!info->always_on || info->is_condition);
		for (p = 0; p < info->n_params; p++)
			g_assert_nonnull(info->roles[p]);
	}
	g_assert_null(lf_quest_op_get_info((LfQuestOp)LF_QUEST_OP_COUNT));
	g_assert_null(lf_quest_op_get_name((LfQuestOp)999));

	/* every classic opcode appears in some row's qbn_opcodes */
	qbn_ops = (GEnumClass *)g_type_class_ref(LF_TYPE_QBN_OPCODE);
	for (i = 0; i < qbn_ops->n_values; i++) {
		g_autofree gchar *hex = NULL;
		gboolean found;
		guint o;

		hex = g_strdup_printf("0x%02x", (guint)qbn_ops->values[i].value);
		found = FALSE;
		for (o = 0; o < LF_QUEST_OP_COUNT && !found; o++) {
			const gchar *list;

			list = lf_quest_op_get_info((LfQuestOp)o)->qbn_opcodes;
			found = list != NULL && strstr(list, hex) != NULL;
		}
		if (!found)
			g_error("classic opcode %s (%s) maps to no IR opcode", hex,
			        qbn_ops->values[i].value_nick);
	}
}

static void
test_symbols(void)
{
	g_autofree gchar *a = NULL;
	g_autofree gchar *b = NULL;
	g_autofree gchar *c = NULL;
	g_autofree gchar *d = NULL;
	LfQuestSourceMode mode;

	a = lf_quest_symbol_strip("_gold_");
	b = lf_quest_symbol_strip("=gold_");
	c = lf_quest_symbol_strip("_one_day_");
	d = lf_quest_symbol_strip("#key");
	g_assert_cmpstr(a, ==, "gold");
	g_assert_cmpstr(b, ==, "gold");
	g_assert_cmpstr(c, ==, "one_day");
	g_assert_cmpstr(d, ==, "key");
	g_assert_cmpuint(lf_quest_symbol_hash("__gold_"), ==, lf_qbn_hash_symbol("gold"));
	g_assert_cmpuint(lf_quest_symbol_hash("S.05"), ==, lf_qbn_hash_symbol("_S.05_"));

	g_assert_true(lf_quest_source_mode_parse("qbn+dfu-override", &mode));
	g_assert_cmpint(mode, ==, LF_QUEST_SOURCE_MODE_QBN_DFU_OVERRIDE);
	g_assert_true(lf_quest_source_mode_parse("qbn-dfu-override", &mode));
	g_assert_true(lf_quest_source_mode_parse("dfu", &mode));
	g_assert_cmpint(mode, ==, LF_QUEST_SOURCE_MODE_DFU);
	g_assert_false(lf_quest_source_mode_parse("both", &mode));
	g_assert_false(lf_quest_source_mode_parse(NULL, &mode));
}

/* --- the IR --- */

/* the builder accepts schema-conforming actions and rejects the rest */
static void
test_ir_builder(void)
{
	g_autoptr(LfQuest) quest = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *dump = NULL;
	LfQuestResource r;
	LfQuestArg args[LF_QUEST_MAX_PARAMS];
	const gchar *lines[] = { "<ce>First _thing_.", "<--->", "Second.", NULL };
	g_auto(GStrv) variant = NULL;
	const LfQuestMessage *message;
	gint place;
	gint item;
	gint clock;
	gint start;
	gint other;
	guint i;

	quest = lf_quest_new("TBUILD", LF_QUEST_SOURCE_BUILDER);
	g_assert_cmpstr(lf_quest_get_name(quest), ==, "TBUILD");
	g_assert_cmpint(lf_quest_get_source(quest), ==, LF_QUEST_SOURCE_BUILDER);
	lf_quest_set_display_name(quest, "Builder");
	lf_quest_set_faction_id(quest, 41);
	g_assert_cmpstr(lf_quest_get_display_name(quest), ==, "Builder");
	g_assert_cmpint(lf_quest_get_faction_id(quest), ==, 41);

	/* resources */
	lf_quest_resource_init(&r, LF_QUEST_RESOURCE_PLACE, "_spot_");
	place = lf_quest_add_resource(quest, &r, &error);
	g_assert_no_error(error);
	g_assert_cmpint(place, ==, 0);
	g_assert_cmpstr(lf_quest_get_resource(quest, 0)->name, ==, "spot");
	g_assert_cmpuint(lf_quest_get_resource(quest, 0)->hash, ==, lf_qbn_hash_symbol("spot"));
	lf_quest_resource_init(&r, LF_QUEST_RESOURCE_ITEM, "thing");
	item = lf_quest_add_resource(quest, &r, &error);
	lf_quest_resource_init(&r, LF_QUEST_RESOURCE_CLOCK, "spot");
	clock = lf_quest_add_resource(quest, &r, &error);
	g_assert_cmpint(clock, ==, -1);
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	lf_quest_resource_init(&r, LF_QUEST_RESOURCE_CLOCK, "__");
	g_assert_cmpint(lf_quest_add_resource(quest, &r, &error), ==, -1);
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	lf_quest_resource_init(&r, LF_QUEST_RESOURCE_CLOCK, "tick");
	clock = lf_quest_add_resource(quest, &r, &error);
	g_assert_no_error(error);
	g_assert_cmpint(lf_quest_find_resource(quest, "=thing_"), ==, item);
	g_assert_cmpint(lf_quest_find_resource(quest, "nothing"), ==, -1);
	g_assert_cmpuint(lf_quest_count_resources(quest, LF_QUEST_RESOURCE_CLOCK), ==, 1);

	/* tasks: separate name space, global links checked */
	start = lf_quest_add_task(quest, "startup", LF_QUEST_TASK_HEADLESS, -1, &error);
	g_assert_no_error(error);
	other = lf_quest_add_task(quest, "_tick_", LF_QUEST_TASK_STANDARD, -1, &error);
	g_assert_no_error(error);
	g_assert_cmpint(lf_quest_add_task(quest, "tick", LF_QUEST_TASK_VARIABLE, -1, &error), ==, -1);
	g_clear_error(&error);
	g_assert_cmpint(lf_quest_add_task(quest, "g", LF_QUEST_TASK_GLOBAL_VAR, 64, &error), ==, -1);
	g_clear_error(&error);
	g_assert_cmpint(lf_quest_add_task(quest, "g", LF_QUEST_TASK_VARIABLE, 3, &error), ==, -1);
	g_clear_error(&error);
	g_assert_cmpint(lf_quest_add_task(quest, "g", LF_QUEST_TASK_GLOBAL_VAR, 3, &error), ==, 2);
	g_assert_no_error(error);
	lf_quest_set_task_kind(quest, 2, LF_QUEST_TASK_STANDARD);
	g_assert_cmpint(lf_quest_get_task(quest, 2)->kind, ==, LF_QUEST_TASK_GLOBAL_VAR);
	g_assert_cmpint(lf_quest_get_headless_task(quest), ==, start);

	/* actions: kinds, counts, ranges */
	lf_quest_arg_resource(&args[0], LF_QUEST_ARG_CLOCK, (guint)clock);
	g_assert_cmpint(lf_quest_add_action(quest, (guint)start, LF_QUEST_OP_START_TIMER, 0,
	                                    args, 1, &error), ==, 0);
	g_assert_no_error(error);
	lf_quest_arg_resource(&args[0], LF_QUEST_ARG_CLOCK, (guint)item);
	g_assert_cmpint(lf_quest_add_action(quest, (guint)start, LF_QUEST_OP_START_TIMER, 0,
	                                    args, 1, &error), ==, -1);
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	lf_quest_arg_resource(&args[0], LF_QUEST_ARG_ITEM, (guint)item);
	g_assert_cmpint(lf_quest_add_action(quest, (guint)start, LF_QUEST_OP_START_TIMER, 0,
	                                    args, 1, &error), ==, -1);
	g_clear_error(&error);
	lf_quest_arg_resource(&args[0], LF_QUEST_ARG_CLOCK, 99);
	g_assert_cmpint(lf_quest_add_action(quest, (guint)start, LF_QUEST_OP_START_TIMER, 0,
	                                    args, 1, &error), ==, -1);
	g_clear_error(&error);
	g_assert_cmpint(lf_quest_add_action(quest, (guint)start, LF_QUEST_OP_START_TIMER, 0,
	                                    args, 2, &error), ==, -1);
	g_clear_error(&error);
	g_assert_cmpint(lf_quest_add_action(quest, 99, LF_QUEST_OP_SAY, 1011, NULL, 0, &error), ==, -1);
	g_clear_error(&error);
	g_assert_cmpint(lf_quest_add_action(quest, 0, (LfQuestOp)500, 0, NULL, 0, &error), ==, -1);
	g_clear_error(&error);
	/* a required argument may not be absent; an optional one may */
	lf_quest_arg_none(&args[0]);
	g_assert_cmpint(lf_quest_add_action(quest, (guint)start, LF_QUEST_OP_START_TIMER, 0,
	                                    args, 1, &error), ==, -1);
	g_clear_error(&error);
	lf_quest_arg_none(&args[0]);
	lf_quest_arg_int(&args[1], LF_QUEST_GIVE_PC_NOTHING);
	g_assert_cmpint(lf_quest_add_action(quest, (guint)other, LF_QUEST_OP_GIVE_PC, 0,
	                                    args, 2, &error), >=, 0);
	g_assert_no_error(error);
	/* a "resource" slot takes any resource kind */
	lf_quest_arg_resource(&args[0], LF_QUEST_ARG_PLACE, (guint)place);
	g_assert_cmpint(lf_quest_add_action(quest, (guint)other, LF_QUEST_OP_ADD_FACE, 0,
	                                    args, 1, &error), >=, 0);
	/* variadic task lists */
	lf_quest_arg_task(&args[0], (guint)other, LF_QUEST_ARG_FLAG_NEGATED);
	lf_quest_arg_task(&args[1], (guint)start, LF_QUEST_ARG_FLAG_OR);
	lf_quest_arg_task(&args[2], 2, 0);
	g_assert_cmpint(lf_quest_add_action(quest, (guint)other, LF_QUEST_OP_WHEN_TASK, 0,
	                                    args, 3, &error), >=, 0);
	g_assert_cmpint(lf_quest_add_action(quest, (guint)other, LF_QUEST_OP_WHEN_TASK, 0,
	                                    args, 0, &error), ==, -1);
	g_clear_error(&error);
	lf_quest_arg_task(&args[0], 50, 0);
	g_assert_cmpint(lf_quest_add_action(quest, (guint)other, LF_QUEST_OP_CLEAR_TASK, 0,
	                                    args, 1, &error), ==, -1);
	g_clear_error(&error);
	/* strings are copied */
	{
		gchar text[] = "song_x";

		lf_quest_arg_string(&args[0], text);
		g_assert_cmpint(lf_quest_add_action(quest, (guint)other, LF_QUEST_OP_PLAY_SONG, 0,
		                                    args, 1, &error), >=, 0);
		text[0] = 'X';
	}
	lf_quest_set_action_origin(quest, 0, 0x0c, 7, "start timer _tick_");

	g_assert_cmpuint(lf_quest_get_action_count(quest), ==, 5);
	g_assert_cmpuint(lf_quest_get_task_action_count(quest, (guint)start), ==, 1);
	g_assert_cmpuint(lf_quest_get_task_action_count(quest, (guint)other), ==, 4);
	g_assert_cmpint(lf_quest_get_task_action(quest, (guint)other, 1)->op, ==, LF_QUEST_OP_ADD_FACE);
	g_assert_cmpstr(lf_quest_get_task_action(quest, (guint)other, 3)->args[0].text, ==, "song_x");
	g_assert_cmpint(lf_quest_get_action(quest, 0)->qbn_opcode, ==, 0x0c);
	g_assert_cmpstr(lf_quest_get_action(quest, 0)->source, ==, "start timer _tick_");
	g_assert_null(lf_quest_get_action(quest, 99));
	g_assert_null(lf_quest_get_task_action(quest, (guint)start, 5));

	/* boxed copies are deep */
	{
		g_autoptr(LfQuestAction) copy = NULL;
		g_autoptr(LfQuestResource) rcopy = NULL;
		g_autoptr(LfQuestTask) tcopy = NULL;
		g_autoptr(LfQuestArg) acopy = NULL;

		copy = lf_quest_action_copy(lf_quest_get_task_action(quest, (guint)other, 3));
		g_assert_cmpstr(copy->args[0].text, ==, "song_x");
		rcopy = lf_quest_resource_copy(lf_quest_get_resource(quest, 0));
		g_assert_cmpstr(rcopy->name, ==, "spot");
		tcopy = lf_quest_task_copy(lf_quest_get_task(quest, 0));
		g_assert_cmpstr(tcopy->name, ==, "startup");
		acopy = lf_quest_arg_copy(&copy->args[0]);
		g_assert_cmpstr(acopy->text, ==, "song_x");
	}

	/* messages: first id wins, variants split at <---> */
	g_assert_true(lf_quest_add_message(quest, 1011, lines));
	g_assert_false(lf_quest_add_message(quest, 1011, NULL));
	message = lf_quest_get_message(quest, 1011);
	g_assert_nonnull(message);
	g_assert_cmpuint(lf_quest_message_get_variant_count(message), ==, 2);
	variant = lf_quest_message_get_variant(message, 1);
	g_assert_cmpuint(g_strv_length(variant), ==, 1);
	g_assert_cmpstr(variant[0], ==, "Second.");
	g_assert_null(lf_quest_message_get_variant(message, 2));
	g_assert_null(lf_quest_get_message(quest, 1012));
	g_assert_cmpuint(lf_quest_get_message_count(quest), ==, 1);
	g_assert_true(lf_quest_get_message_at(quest, 0) == message);

	dump = lf_quest_dump(quest);
	g_test_message("%s", dump);
	g_assert_nonnull(strstr(dump, "start-timer clock:tick"));
	g_assert_nonnull(strstr(dump, "when-task not:task:tick or:task:startup task:g"));
	for (i = 0; i < 5; i++)
		g_assert_nonnull(lf_quest_get_action(quest, i));
}

/* --- the classic front end --- */

static LfQuest *
fixture_quest(gboolean symbols)
{
	g_autoptr(GBytes) qbn_bytes = NULL;
	g_autoptr(GBytes) qrc_bytes = NULL;
	g_autoptr(LfQbnFile) qbn = NULL;
	g_autoptr(LfQrcFile) qrc = NULL;
	g_autoptr(GError) error = NULL;
	LfQuest *quest;

	qbn_bytes = lf_tq_qbn(symbols, LF_TQ_CORRUPT_NONE);
	qrc_bytes = lf_tq_qrc();
	qbn = lf_qbn_file_new_from_bytes(qbn_bytes, &error);
	g_assert_no_error(error);
	qrc = lf_qrc_file_new_from_bytes(qrc_bytes, &error);
	g_assert_no_error(error);
	quest = lf_quest_new_from_qbn("TQFIX", qbn, qrc, &error);
	g_assert_no_error(error);
	g_assert_nonnull(quest);
	return quest;
}

/*
 * The invented classic quest: every record becomes a resource with its
 * classic attributes, states become tasks, the start-up actions form
 * the headless task, and each action maps to its IR opcode.
 */
static void
test_qbn_front_end(void)
{
	g_autoptr(LfQuest) quest = NULL;
	g_autofree gchar *dump = NULL;
	const LfQuestResource *r;
	const LfQuestAction *a;
	gint t;

	quest = fixture_quest(TRUE);
	dump = lf_quest_dump(quest);
	g_test_message("%s", dump);
	g_assert_cmpint(lf_quest_get_source(quest), ==, LF_QUEST_SOURCE_QBN);

	/* resources: items, persons, places, clocks, foes in that order */
	g_assert_cmpuint(lf_quest_get_resource_count(quest), ==, 6);
	r = lf_quest_get_resource(quest, resource(quest, "letter"));
	g_assert_cmpint(r->item_kind, ==, LF_QUEST_ITEM_ITEM);
	g_assert_cmpint(r->item_group, ==, 9);
	g_assert_cmpint(r->item_subgroup, ==, 5);
	g_assert_cmpuint(r->used_message, ==, 1001);
	r = lf_quest_get_resource(quest, resource(quest, "gold"));
	g_assert_cmpint(r->item_kind, ==, LF_QUEST_ITEM_GOLD);
	g_assert_cmpint(r->gold_min, ==, 30);
	g_assert_cmpint(r->gold_max, ==, 75);
	r = lf_quest_get_resource(quest, resource(quest, "contact"));
	g_assert_cmpint(r->person_group, ==, -3);
	g_assert_cmpint(r->person_faction, ==, 1);
	g_assert_cmpint(r->person_face, ==, 4);
	g_assert_cmpint(r->person_locality, ==, LF_QUEST_LOCALITY_REMOTE);
	g_assert_cmpuint(r->info_message, ==, 1002);
	g_assert_cmpuint(r->rumors_message, ==, 1003);
	r = lf_quest_get_resource(quest, resource(quest, "cave"));
	g_assert_cmpint(r->place_scope, ==, LF_QUEST_PLACE_REMOTE);
	g_assert_cmpint(r->place_p1, ==, 1);
	g_assert_cmpint(r->place_p2, ==, -1);
	g_assert_cmpint(r->place_p3, ==, 0);
	r = lf_quest_get_resource(quest, resource(quest, "timer"));
	g_assert_cmpint(r->kind, ==, LF_QUEST_RESOURCE_CLOCK);
	g_assert_cmpuint(r->clock_flags, ==, 0x11);
	g_assert_cmpuint(r->clock_type, ==, 2);
	g_assert_cmpuint(r->clock_n_values, ==, 2);
	g_assert_cmpint(r->clock_min_seconds, ==, 3600);
	g_assert_cmpint(r->clock_max_seconds, ==, 7200);
	r = lf_quest_get_resource(quest, resource(quest, "bandit"));
	g_assert_cmpint(r->foe_type, ==, 129);
	g_assert_cmpint(r->foe_count, ==, 2);
	g_assert_cmpint(r->qbn_record, ==, 0);

	/* tasks: start-up first, then one per state */
	g_assert_cmpuint(lf_quest_get_task_count(quest), ==, 4);
	g_assert_cmpint(lf_quest_get_headless_task(quest), ==, 0);
	g_assert_cmpint(lf_quest_get_task(quest, task(quest, "timer"))->kind, ==, LF_QUEST_TASK_VARIABLE);
	g_assert_cmpint(lf_quest_get_task(quest, task(quest, "done"))->kind, ==, LF_QUEST_TASK_GLOBAL_VAR);
	g_assert_cmpint(lf_quest_get_task(quest, task(quest, "done"))->global_var, ==, 7);
	g_assert_cmpint(lf_quest_get_task(quest, task(quest, "met"))->kind, ==, LF_QUEST_TASK_STANDARD);
	g_assert_cmpint(lf_quest_get_task(quest, task(quest, "met"))->qbn_state, ==, 2);

	/* the start-up actions */
	g_assert_cmpuint(lf_quest_get_task_action_count(quest, 0), ==, 3);
	g_assert_cmpint(lf_quest_get_task_action(quest, 0, 0)->op, ==, LF_QUEST_OP_START_TIMER);
	a = lf_quest_get_task_action(quest, 0, 1);
	g_assert_cmpint(a->op, ==, LF_QUEST_OP_PLACE_FOE);
	g_assert_cmpint(a->args[0].index, ==, (gint)resource(quest, "bandit"));
	g_assert_cmpint(a->args[1].index, ==, (gint)resource(quest, "cave"));
	g_assert_cmpint(a->args[2].value, ==, -1);
	a = lf_quest_get_task_action(quest, 0, 2);
	g_assert_cmpint(a->op, ==, LF_QUEST_OP_LOG_MESSAGE);
	g_assert_cmpuint(a->message, ==, 1000);
	g_assert_cmpint(a->args[0].value, ==, 0);
	g_assert_cmpint(a->qbn_opcode, ==, 0x17);
	g_assert_cmpint(a->qbn_record, ==, 5);

	/* met: clicked npc with the record's message */
	t = (gint)task(quest, "met");
	a = lf_quest_get_task_action(quest, (guint)t, 0);
	g_assert_cmpint(a->op, ==, LF_QUEST_OP_CLICKED_NPC);
	g_assert_cmpuint(a->message, ==, 1001);
	g_assert_cmpint(a->args[1].kind, ==, LF_QUEST_ARG_NONE);

	/* done: when met and not timer; give pc gold; clear met; end quest */
	t = (gint)task(quest, "done");
	g_assert_cmpuint(lf_quest_get_task_action_count(quest, (guint)t), ==, 4);
	a = lf_quest_get_task_action(quest, (guint)t, 0);
	g_assert_cmpint(a->op, ==, LF_QUEST_OP_WHEN_TASK);
	g_assert_cmpuint(a->n_args, ==, 2);
	g_assert_cmpint(a->args[0].index, ==, (gint)task(quest, "met"));
	g_assert_cmpuint(a->args[0].flags, ==, 0);
	g_assert_cmpint(a->args[1].index, ==, (gint)task(quest, "timer"));
	g_assert_cmpuint(a->args[1].flags, ==, LF_QUEST_ARG_FLAG_NEGATED);
	a = lf_quest_get_task_action(quest, (guint)t, 1);
	g_assert_cmpint(a->op, ==, LF_QUEST_OP_GIVE_PC);
	g_assert_cmpint(a->args[0].index, ==, (gint)resource(quest, "gold"));
	g_assert_cmpint(a->args[1].value, ==, LF_QUEST_GIVE_PC_OFFER);
	a = lf_quest_get_task_action(quest, (guint)t, 2);
	g_assert_cmpint(a->op, ==, LF_QUEST_OP_CLEAR_TASK);
	g_assert_cmpuint(a->n_args, ==, 1);
	g_assert_cmpint(lf_quest_get_task_action(quest, (guint)t, 3)->op, ==, LF_QUEST_OP_END_QUEST);

	/* messages: the duplicate 1001 keeps the first */
	g_assert_cmpuint(lf_quest_get_message_count(quest), ==, 4);
	g_assert_nonnull(lf_quest_get_message(quest, 1002));
	{
		g_autofree gchar *joined = NULL;

		joined = g_strjoinv("|", lf_quest_get_message(quest, 1002)->lines);
		g_assert_nonnull(strstr(joined, "_contact_"));
	}
}

/* without the symbol table, names come from QRC macros or default to Template's */
static void
test_qbn_names_without_symbols(void)
{
	g_autoptr(LfQuest) quest = NULL;

	quest = fixture_quest(FALSE);
	g_assert_cmpint(lf_quest_find_resource(quest, "contact"), >=, 0);
	g_assert_cmpint(lf_quest_find_resource(quest, "cave"), >=, 0);
	g_assert_cmpint(lf_quest_find_resource(quest, "timer"), >=, 0);
	g_assert_cmpint(lf_quest_find_resource(quest, "I.00"), >=, 0);
	g_assert_cmpint(lf_quest_find_resource(quest, "I.01"), >=, 0);
	g_assert_cmpint(lf_quest_find_resource(quest, "F.00"), >=, 0);
	g_assert_cmpint(lf_quest_find_task(quest, "timer"), >=, 0);
	g_assert_cmpint(lf_quest_find_task(quest, "S.01"), >=, 0);
	g_assert_cmpint(lf_quest_find_task(quest, "S.02"), >=, 0);
	g_assert_cmpint(lf_quest_find_task(quest, "startup"), ==, 0);
}

/* QRC text to markup: centred lines, alternatives */
static void
test_qrc_lines(void)
{
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(LfQrcFile) qrc = NULL;
	g_autoptr(GError) error = NULL;
	g_auto(GStrv) lines = NULL;

	bytes = lf_tq_qrc();
	qrc = lf_qrc_file_new_from_bytes(bytes, &error);
	g_assert_no_error(error);
	lines = lf_quest_qrc_message_lines(qrc, (guint)lf_qrc_file_find_record(qrc, 1002), &error);
	g_assert_no_error(error);
	g_assert_nonnull(lines);
	g_assert_cmpuint(g_strv_length(lines), >, 0);
	g_assert_null(lf_quest_qrc_message_lines(qrc, 99, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
}

/* --- the Daggerfall Unity front end --- */

static void
test_dfu_tables(void)
{
	g_autoptr(LfQuestDfuTables) t = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *dir = NULL;
	g_autofree gchar *stripped = NULL;
	gint value;

	t = lf_tqm_tables();
	g_assert_true(lf_quest_dfu_tables_lookup(t, LF_QUEST_DFU_TABLE_PLACES, "capital", "p1", &value));
	g_assert_cmpint(value, ==, 0x3001);
	g_assert_true(lf_quest_dfu_tables_lookup(t, LF_QUEST_DFU_TABLE_PLACES, "townhall", "p3", &value));
	g_assert_cmpint(value, ==, -1);
	g_assert_false(lf_quest_dfu_tables_lookup(t, LF_QUEST_DFU_TABLE_PLACES, "Tavern", "p1", &value));
	g_assert_false(lf_quest_dfu_tables_lookup(t, LF_QUEST_DFU_TABLE_PLACES, "tavern", "p9", &value));
	g_assert_true(lf_quest_dfu_tables_has(t, LF_QUEST_DFU_TABLE_FOES, "Bandit_Lord"));
	g_assert_cmpuint(lf_quest_dfu_tables_get_row_count(t, LF_QUEST_DFU_TABLE_FACTIONS), ==, 6);

	/* parse errors leave the table as it was */
	g_assert_false(lf_quest_dfu_tables_load_text(t, LF_QUEST_DFU_TABLE_FOES, "1, x\n", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_false(lf_quest_dfu_tables_load_text(t, LF_QUEST_DFU_TABLE_FOES,
	                                             "schema: *id,*name\n", &error));
	g_clear_error(&error);
	g_assert_false(lf_quest_dfu_tables_load_text(t, LF_QUEST_DFU_TABLE_FOES,
	                                             "schema: id,name\n", &error));
	g_clear_error(&error);
	g_assert_false(lf_quest_dfu_tables_load_text(t, LF_QUEST_DFU_TABLE_FOES,
	                                             "schema: id,*name\n1, a, b\n", &error));
	g_clear_error(&error);
	g_assert_cmpuint(lf_quest_dfu_tables_get_row_count(t, LF_QUEST_DFU_TABLE_FOES), ==, 3);

	/* from a directory: required tables must exist, optional ones may not */
	dir = g_dir_make_tmp("lf-quest-tables-XXXXXX", &error);
	g_assert_no_error(error);
	lf_tqm_write_tables(dir);
	{
		g_autoptr(LfQuestDfuTables) loaded = NULL;
		g_autofree gchar *sounds = NULL;
		g_autofree gchar *places = NULL;

		loaded = lf_quest_dfu_tables_new_from_dir(dir, &error);
		g_assert_no_error(error);
		g_assert_cmpuint(lf_quest_dfu_tables_get_row_count(loaded, LF_QUEST_DFU_TABLE_SOUNDS), ==, 1);
		g_clear_object(&loaded);

		sounds = g_build_filename(dir, "Quests-Sounds.txt", NULL);
		g_assert_cmpint(g_unlink(sounds), ==, 0);
		loaded = lf_quest_dfu_tables_new_from_dir(dir, &error);
		g_assert_no_error(error);
		g_assert_cmpuint(lf_quest_dfu_tables_get_row_count(loaded, LF_QUEST_DFU_TABLE_SOUNDS), ==, 0);
		g_clear_object(&loaded);

		places = g_build_filename(dir, "Quests-Places.txt", NULL);
		g_assert_cmpint(g_unlink(places), ==, 0);
		loaded = lf_quest_dfu_tables_new_from_dir(dir, &error);
		g_assert_null(loaded);
		g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
		g_clear_error(&error);
	}
	lf_tqm_write_tables(dir);
	{
		g_autofree gchar *path = NULL;
		GDir *handle;
		const gchar *entry;

		handle = g_dir_open(dir, 0, NULL);
		while ((entry = g_dir_read_name(handle)) != NULL) {
			path = g_build_filename(dir, entry, NULL);
			g_unlink(path);
			g_clear_pointer(&path, g_free);
		}
		g_dir_close(handle);
		g_rmdir(dir);
	}
	stripped = lf_quest_dfu_find_tables_dir("/nonexistent/path");
	g_assert_null(stripped);
}

/* the main invented quest: every resource form and task form */
static void
test_dfu_parse_main(void)
{
	g_autoptr(LfQuest) quest = NULL;
	g_autofree gchar *dump = NULL;
	const LfQuestResource *r;
	const LfQuestTask *t;
	const LfQuestAction *a;
	guint headless;

	quest = lf_tqm_parse(lf_tqm_quest_main);
	dump = lf_quest_dump(quest);
	g_test_message("%s", dump);
	g_assert_cmpstr(lf_quest_get_name(quest), ==, "TQMAIN");
	g_assert_cmpstr(lf_quest_get_display_name(quest), ==, "The Lantern Errand");
	g_assert_cmpint(lf_quest_get_source(quest), ==, LF_QUEST_SOURCE_DFU);

	/* messages, fixed names through the static table */
	g_assert_cmpuint(lf_quest_get_message_count(quest), ==, 8);
	g_assert_nonnull(lf_quest_get_message(quest, 1000));
	g_assert_cmpstr(lf_quest_get_message(quest, 1000)->lines[0], ==,
	                "<ce>Carry this lamp to _inn_ in __inn_, %pcn.");
	g_assert_cmpuint(lf_quest_message_get_variant_count(lf_quest_get_message(quest, 1011)), ==, 2);

	/* resources */
	g_assert_cmpuint(lf_quest_get_resource_count(quest), ==, 7);
	r = lf_quest_get_resource(quest, resource(quest, "lantern"));
	g_assert_cmpint(r->item_group, ==, 25);
	g_assert_cmpint(r->item_subgroup, ==, -1);
	g_assert_cmpstr(r->item_name, ==, "trinket");
	g_assert_cmpuint(r->used_message, ==, 1011);
	r = lf_quest_get_resource(quest, resource(quest, "reward"));
	g_assert_cmpint(r->item_kind, ==, LF_QUEST_ITEM_GOLD);
	g_assert_cmpint(r->gold_min, ==, 10);
	g_assert_cmpint(r->gold_max, ==, 20);
	r = lf_quest_get_resource(quest, resource(quest, "giver"));
	g_assert_cmpint(r->person_group, ==, LF_QUEST_PERSON_GROUP_QUESTOR);
	g_assert_cmpuint(r->info_message, ==, 1012);
	r = lf_quest_get_resource(quest, resource(quest, "knight"));
	g_assert_cmpint(r->person_group, ==, LF_QUEST_PERSON_GROUP_FACTION);
	g_assert_cmpint(r->person_faction, ==, 500);
	g_assert_cmpstr(r->person_individual, ==, "Sir_Testalot");
	g_assert_cmpint(r->person_gender, ==, LF_QUEST_GENDER_MALE);
	r = lf_quest_get_resource(quest, resource(quest, "inn"));
	g_assert_cmpint(r->place_scope, ==, LF_QUEST_PLACE_REMOTE);
	g_assert_cmpint(r->place_p1, ==, 0);
	g_assert_cmpint(r->place_p2, ==, 15);
	g_assert_cmpint(r->place_p3, ==, 0);
	g_assert_cmpstr(r->place_site, ==, "tavern");
	r = lf_quest_get_resource(quest, resource(quest, "deadline"));
	g_assert_cmpuint(r->clock_flags, ==, 1);
	g_assert_cmpuint(r->clock_type, ==, 1);
	g_assert_cmpuint(r->clock_n_values, ==, 2);
	g_assert_cmpint(r->clock_min_seconds, ==, 86400);
	g_assert_cmpint(r->clock_max_seconds, ==, 0);
	r = lf_quest_get_resource(quest, resource(quest, "rats"));
	g_assert_cmpint(r->foe_type, ==, 0);
	g_assert_cmpint(r->foe_count, ==, 2);

	/* tasks in file order, the start-up block first */
	headless = (guint)lf_quest_get_headless_task(quest);
	g_assert_cmpuint(headless, ==, 0);
	g_assert_cmpuint(lf_quest_get_task_action_count(quest, headless), ==, 5);
	g_assert_cmpint(lf_quest_get_task(quest, task(quest, "arrived"))->kind, ==, LF_QUEST_TASK_VARIABLE);
	t = lf_quest_get_task(quest, task(quest, "flagged"));
	g_assert_cmpint(t->kind, ==, LF_QUEST_TASK_GLOBAL_VAR);
	g_assert_cmpint(t->global_var, ==, 7);
	t = lf_quest_get_task(quest, lf_quest_get_task_count(quest) - 1);
	g_assert_cmpint(t->kind, ==, LF_QUEST_TASK_PERSIST_UNTIL);
	g_assert_cmpint(t->target, ==, (gint)task(quest, "finish"));

	/* actions */
	a = lf_quest_get_task_action(quest, headless, 4);
	g_assert_cmpint(a->op, ==, LF_QUEST_OP_PC_AT);
	g_assert_cmpuint(a->message, ==, 1013);
	g_assert_cmpint(a->args[0].index, ==, (gint)resource(quest, "inn"));
	g_assert_cmpint(a->args[1].index, ==, (gint)task(quest, "arrived"));
	g_assert_cmpstr(a->source, ==, "pc at _inn_ set _arrived_ saying 1013");
	a = lf_quest_get_task_action(quest, task(quest, "hunt"), 1);
	g_assert_cmpint(a->op, ==, LF_QUEST_OP_CREATE_FOE);
	g_assert_cmpint(a->args[1].value, ==, 1);
	g_assert_cmpint(a->args[2].value, ==, 3);
	g_assert_cmpint(a->args[3].value, ==, 100);
	g_assert_cmpint(a->args[4].value, ==, 0);
	g_assert_cmpuint(a->message, ==, 1015);
	a = lf_quest_get_task_action(quest, task(quest, "finish"), 0);
	g_assert_cmpint(a->op, ==, LF_QUEST_OP_WHEN_TASK);
	g_assert_cmpuint(a->n_args, ==, 2);
	a = lf_quest_get_task_action(quest, task(quest, "finish"), 3);
	g_assert_cmpint(a->op, ==, LF_QUEST_OP_START_QUEST);
	g_assert_cmpstr(a->args[2].text, ==, "TQSUB");
}

/*
 * One line per action template: every IR opcode Daggerfall Unity text
 * can express appears.  Three cannot: the two classic-only opcodes and
 * unrestrain foe, which Daggerfall Unity's template order parses as
 * restrain foe (its pattern matches inside "unrestrain foe").  The same
 * order makes "clicked foe F say N" a say action.
 */
static void
test_dfu_parse_all_actions(void)
{
	g_autoptr(LfQuest) quest = NULL;
	g_autofree guint *counts = NULL;
	const LfQuestAction *a;
	guint headless;
	guint i;

	quest = lf_tqm_parse(lf_tqm_quest_all_actions);
	counts = op_histogram(quest);
	for (i = 0; i < LF_QUEST_OP_COUNT; i++) {
		gboolean unreachable;

		unreachable = i == LF_QUEST_OP_PLAY_SOUND_ONCE || i == LF_QUEST_OP_PLACE_UNKNOWN ||
		              i == LF_QUEST_OP_UNRESTRAIN_FOE;
		if (unreachable)
			g_assert_cmpuint(counts[i], ==, 0);
		else if (counts[i] == 0)
			g_error("no action parsed to %s", lf_quest_op_get_name((LfQuestOp)i));
	}

	headless = (guint)lf_quest_get_headless_task(quest);
	for (i = 0; i < lf_quest_get_task_action_count(quest, headless); i++) {
		a = lf_quest_get_task_action(quest, headless, i);
		if (g_strcmp0(a->source, "unrestrain foe _beast_") == 0)
			g_assert_cmpint(a->op, ==, LF_QUEST_OP_RESTRAIN_FOE);
		if (a->op == LF_QUEST_OP_PROMPT_MULTI) {
			g_assert_cmpint(a->args[0].value, ==, 1);
			g_assert_cmpint(a->args[4].value, ==, 3);
			g_assert_cmpint(a->args[5].index, ==, (gint)task(quest, "t3"));
			g_assert_cmpint(a->args[6].kind, ==, LF_QUEST_ARG_NONE);
			g_assert_cmpuint(a->message, ==, 1011);
		}
		if (a->op == LF_QUEST_OP_PAY_MONEY) {
			g_assert_cmpint(a->args[0].value, ==, 10);
			g_assert_cmpint(a->args[1].value, ==, 1);
		}
		if (a->op == LF_QUEST_OP_CAST_SPELL_ON_FOE && a->args[3].value == 1)
			g_assert_cmpstr(a->args[2].text, ==, "Zap");
		if (a->op == LF_QUEST_OP_CAST_SPELL_ON_FOE && a->args[3].value == 0)
			g_assert_cmpint(a->args[1].value, ==, 12);
		if (a->op == LF_QUEST_OP_MAKE_PC_DISEASED)
			g_assert_cmpint(a->args[0].value, ==, 3);
		if (a->op == LF_QUEST_OP_PLAY_SOUND)
			g_assert_cmpint(a->args[0].value, ==, 44);
		if (a->op == LF_QUEST_OP_CHANGE_REPUTE_WITH)
			g_assert_cmpint(a->args[1].value, ==, 5);
		if (a->op == LF_QUEST_OP_LEGAL_REPUTE)
			g_assert_cmpint(a->args[0].value, ==, -3);
		if (a->op == LF_QUEST_OP_TELEPORT_PC && a->args[2].value == 1)
			g_assert_cmpint(a->args[1].value, ==, 2);
		if (a->op == LF_QUEST_OP_TRAIN_PC)
			g_assert_cmpint(a->args[0].value, ==, LF_SKILL_ETIQUETTE);
		if (a->op == LF_QUEST_OP_CLEAR_TASK)
			g_assert_cmpuint(a->n_args, ==, 2);
		if (a->op == LF_QUEST_OP_PICK_ONE_OF)
			g_assert_cmpuint(a->n_args, ==, 2);
	}

	/* the condition task; its last line parsed as "say 1011" */
	a = lf_quest_get_task_action(quest, task(quest, "conds"),
	                             lf_quest_get_task_action_count(quest, task(quest, "conds")) - 1);
	g_assert_cmpint(a->op, ==, LF_QUEST_OP_SAY);
	g_assert_cmpuint(a->message, ==, 1011);
	a = lf_quest_get_task_action(quest, task(quest, "conds"), 5);
	g_assert_cmpint(a->op, ==, LF_QUEST_OP_WHEN_TASK);
	g_assert_cmpuint(a->args[1].flags, ==, LF_QUEST_ARG_FLAG_OR | LF_QUEST_ARG_FLAG_NEGATED);
	a = lf_quest_get_task_action(quest, task(quest, "conds"), 0);
	g_assert_cmpint(a->op, ==, LF_QUEST_OP_WHEN_PC_ENTERS_EXITS);
	g_assert_cmpint(a->args[0].value, ==, 1);
	g_assert_cmpint(a->args[1].value, ==, 1);
	a = lf_quest_get_task_action(quest, task(quest, "conds"), 1);
	g_assert_cmpint(a->op, ==, LF_QUEST_OP_WHEN_NPC_IS_AVAILABLE);
	g_assert_cmpint(a->args[0].value, ==, 500);
	a = lf_quest_get_task_action(quest, task(quest, "conds"), 13);
	g_assert_cmpint(a->op, ==, LF_QUEST_OP_DAILY_FROM);
	g_assert_cmpint(a->args[0].value, ==, 6 * 60);
	g_assert_cmpint(a->args[1].value, ==, 18 * 60);
	a = lf_quest_get_task_action(quest, task(quest, "conds"), 17);
	g_assert_cmpint(a->op, ==, LF_QUEST_OP_CLIMATE);
	g_assert_cmpint(a->args[0].value, ==, 2);
	g_assert_cmpint(a->args[1].value, ==, 1);

	/* the person forms */
	g_assert_cmpint(lf_quest_get_resource(quest, resource(quest, "lord"))->person_faction, ==, 77);
	g_assert_cmpint(lf_quest_get_resource(quest, resource(quest, "priest"))->person_group, ==, -2);
	g_assert_true(lf_quest_get_resource(quest, resource(quest, "priest"))->person_at_home);
	g_assert_cmpint(lf_quest_get_resource(quest, resource(quest, "priest"))->person_locality, ==,
	                LF_QUEST_LOCALITY_LOCAL);
	g_assert_cmpint(lf_quest_get_resource(quest, resource(quest, "keep"))->place_scope, ==,
	                LF_QUEST_PLACE_FIXED);
	g_assert_cmpuint(lf_quest_get_resource(quest, resource(quest, "timer"))->clock_n_values, ==, 1);
	g_assert_cmpint(lf_quest_get_resource(quest, resource(quest, "timer"))->clock_min_seconds, ==, 1800);
}

/* parse failures where Daggerfall Unity throws */
static void
test_dfu_errors(void)
{
	static const struct {
		const gchar *what;
		const gchar *text;
	} cases[] = {
		{ "no name", "QRC:\nMessage:  1011\nx\n\nQBN:\n\tsay 1011\n" },
		{ "no QRC", "Quest: T\nQBN:\n\tsay 1011\n" },
		{ "no QBN", "Quest: T\nQRC:\nMessage:  1011\nx\n" },
		{ "bad header", "Quest: T\nQRC:\nBogus:  1011\nx\n\nQBN:\n\tsay 1011\n" },
		{ "bad id", "Quest: T\nQRC:\nMessage:  ten\nx\n\nQBN:\n\tsay 1011\n" },
		{ "unknown item", "Quest: T\nQRC:\nMessage:  1011\nx\n\nQBN:\nItem _a_ widget\n" },
		{ "unknown place", "Quest: T\nQRC:\nMessage:  1011\nx\n\nQBN:\nPlace _a_ remote palace\n" },
		{ "no place scope", "Quest: T\nQRC:\nMessage:  1011\nx\n\nQBN:\nPlace _a_ nearby tavern\n" },
		{ "bad fixed place", "Quest: T\nQRC:\nMessage:  1011\nx\n\nQBN:\nPlace _a_ permanent tavern\n" },
		{ "unknown foe", "Quest: T\nQRC:\nMessage:  1011\nx\n\nQBN:\nFoe _a_ is Dragon\n" },
		{ "faceless person", "Quest: T\nQRC:\nMessage:  1011\nx\n\nQBN:\nPerson _a_ male\n" },
		{ "three times", "Quest: T\nQRC:\nMessage:  1011\nx\n\nQBN:\nClock _c_ 1 2 3\n" },
		{ "two headless blocks", "Quest: T\nQRC:\nMessage:  1011\nx\n\nQBN:\n\tsay 1011\n\n\tsay 1011\n" },
		{ "duplicate task", "Quest: T\nQRC:\nMessage:  1011\nx\n\nQBN:\nvariable _a_\nvariable _a_\n" },
		{ "duplicate resource", "Quest: T\nQRC:\nMessage:  1011\nx\n\nQBN:\nFoe _a_ is Rat\nFoe _a_ is Rat\n" }
	};
	g_autoptr(LfQuestDfuTables) t = NULL;
	guint i;

	t = lf_tqm_tables();
	for (i = 0; i < G_N_ELEMENTS(cases); i++) {
		g_autoptr(GError) error = NULL;
		g_autoptr(LfQuest) quest = NULL;

		quest = lf_quest_new_from_dfu_text(cases[i].text, t, 0, NULL, &error);
		g_test_message("%s: %s", cases[i].what, error != NULL ? error->message : "(no error)");
		g_assert_null(quest);
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	}
}

/* what Daggerfall Unity only logs: the action is dropped, a warning kept */
static void
test_dfu_warnings(void)
{
	g_autoptr(LfQuestDfuTables) t = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(LfQuest) quest = NULL;
	g_auto(GStrv) warnings = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *dir = NULL;

	t = lf_tqm_tables();
	quest = lf_quest_new_from_dfu_text(
		"Quest: TW\r\nQRC:\r\nMessage:  1011\r\nfirst\r\n\r\nsecond after a break\r\n\r\n\r\n"
		"QBN:\r\nFoe _f_ is Rat\r\n\r\n"
		"\tjuggle three apples\r\n"
		"\tstart task _ghost_\r\n"
		"\tkilled _nobody_\r\n"
		"\tsay 1011\r\n"
		"\tcast Nothing spell on _f_\r\n"
		"\tpc at any palace set _x_\r\n"
		"\r\nvariable _x_\r\n",
		t, 0, &warnings, &error);
	g_assert_no_error(error);
	g_assert_nonnull(quest);
	g_assert_cmpuint(g_strv_length(warnings), ==, 4);
	g_assert_nonnull(strstr(warnings[0], "action not found"));
	g_assert_nonnull(strstr(warnings[1], "no task"));
	g_assert_nonnull(strstr(warnings[2], "no resource"));
	g_assert_nonnull(strstr(warnings[3], "palace"));
	/* say, and cast with an unknown spell (id -1) survive */
	g_assert_cmpuint(lf_quest_get_action_count(quest), ==, 2);
	g_assert_cmpint(lf_quest_get_action(quest, 1)->args[1].value, ==, -1);
	/* a paragraph break inside a message is one space line */
	g_assert_cmpuint(g_strv_length(lf_quest_get_message(quest, 1011)->lines), ==, 3);
	g_assert_cmpstr(lf_quest_get_message(quest, 1011)->lines[1], ==, " ");

	/* from a file, and a missing file */
	dir = g_dir_make_tmp("lf-quest-dfu-XXXXXX", &error);
	g_assert_no_error(error);
	path = g_build_filename(dir, "TQMAIN.txt", NULL);
	g_assert_true(g_file_set_contents(path, lf_tqm_quest_main, -1, &error));
	g_clear_object(&quest);
	quest = lf_quest_new_from_dfu_file(path, t, 41, NULL, &error);
	g_assert_no_error(error);
	g_assert_cmpint(lf_quest_get_faction_id(quest), ==, 41);
	g_unlink(path);
	g_clear_object(&quest);
	quest = lf_quest_new_from_dfu_file(path, t, 0, NULL, &error);
	g_assert_null(quest);
	g_assert_nonnull(error);
	g_rmdir(dir);
}

/* --- the machine --- */

/* the invented main quest from offer to reward, with every event */
static void
test_machine_main_flow(void)
{
	g_autoptr(LfTqmWorld) world = NULL;
	g_autoptr(LfQuestMachine) machine = NULL;
	g_autoptr(LfQuest) quest = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(GPtrArray) log = NULL;
	const LfQuestBinding *binding;
	guint64 uid;
	guint64 sub;
	gboolean running;
	gint remaining;
	guint inn;
	guint *prompts;
	guint n_prompts;

	world = lf_tqm_world_new();
	machine = new_machine(world);
	quest = lf_tqm_parse(lf_tqm_quest_main);
	inn = resource(quest, "inn");
	uid = lf_quest_machine_start_quest(machine, quest, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(uid, !=, 0);
	g_assert_cmpint(lf_quest_machine_get_status(machine, uid), ==, LF_QUEST_STATUS_ACTIVE);
	g_assert_cmpuint(lf_quest_machine_find_quest(machine, "tqmain"), ==, uid);
	g_assert_true(lf_quest_machine_get_quest(machine, uid) == quest);

	/* bindings come from the world; gold from the range */
	binding = lf_quest_machine_get_binding(machine, uid, "inn");
	g_assert_cmpstr(binding->name, ==, "Site-inn");
	binding = lf_quest_machine_get_binding(machine, uid, "_reward_");
	g_assert_cmpint(binding->gold, >=, 10);
	g_assert_cmpint(binding->gold, <=, 20);

	/* start-up */
	ticks(machine, 1);
	/* M24: the inn is the running quest's site (a house there is unlocked) */
	g_assert_true(lf_quest_machine_is_building_site(machine, 100 + (gint)inn, 200, -1));
	g_assert_false(lf_quest_machine_is_building_site(machine, 100 + (gint)inn, 201, -1));
	g_assert_false(lf_quest_machine_is_building_site(machine, 100 + (gint)inn, 200, 7));
	lf_tqm_world_assert_logged(world, "give:lantern:-:silently");
	lf_tqm_world_assert_logged(world, "place:rats:Site-inn:-1");
	g_assert_true(lf_quest_machine_get_clock(machine, uid, "deadline", &running, &remaining));
	g_assert_true(running);
	g_assert_cmpint(remaining, ==, 86400);
	log = lf_quest_machine_get_log(machine, uid);
	g_assert_cmpuint(log->len, ==, 1);
	g_assert_cmpuint(((LfQuestLogEntry *)g_ptr_array_index(log, 0))->message, ==, 1010);
	g_assert_cmpstr(((LfQuestLogEntry *)g_ptr_array_index(log, 0))->lines[0], ==,
	                "I must reach Site-inn within 1 days.");

	g_assert_false(lf_quest_machine_is_task_set(machine, uid, "arrived"));

	/* the questor's offer expands every macro form */
	{
		g_auto(GStrv) offer = NULL;

		offer = lf_quest_machine_expand_message(machine, uid, 1000, 0);
		g_assert_cmpstr(offer[0], ==, "<ce>Carry this lamp to Site-inn in Testburg, Testa Player.");
		g_assert_null(lf_quest_machine_expand_message(machine, uid, 4444, 0));
	}

	/* arriving: pc at sets the task and says 1013 once; the prompt follows */
	lf_tqm_world_go_to_place(world, inn);
	ticks(machine, 1);
	g_assert_true(lf_quest_machine_is_task_set(machine, uid, "arrived"));
	lf_tqm_world_assert_logged(world, "message:popup:1013:You reach Site-inn.");
	lf_tqm_world_assert_logged(world, "prompt:1:1014:0,1");
	ticks(machine, 3);
	g_assert_cmpuint(lf_tqm_world_count(world, "message:popup:1013"), ==, 1);
	g_assert_cmpuint(lf_tqm_world_count(world, "prompt:"), ==, 1);
	prompts = lf_quest_machine_get_pending_prompts(machine, &n_prompts);
	g_assert_cmpuint(n_prompts, ==, 1);
	g_assert_cmpuint(prompts[0], ==, world->last_prompt);
	g_free(prompts);

	/* yes: say 1011, the global flag goes up */
	g_assert_false(lf_quest_machine_answer_prompt(machine, world->last_prompt, 7));
	g_assert_true(lf_quest_machine_answer_prompt(machine, world->last_prompt, 0));
	g_assert_false(lf_quest_machine_answer_prompt(machine, world->last_prompt, 0));
	ticks(machine, 1);
	g_assert_true(lf_quest_machine_is_task_set(machine, uid, "yes"));
	lf_tqm_world_assert_logged(world, "message:popup:1011:The lamp Thing-lantern");
	g_assert_true(lf_quest_machine_get_global(machine, 7));
	g_assert_true(lf_quest_machine_is_task_set(machine, uid, "flagged"));

	/* the hunt: a spawn every game minute, the message once */
	world->time += 60;
	ticks(machine, 1);
	g_assert_cmpuint(lf_tqm_world_count(world, "spawn:rats:2:0"), ==, 1);
	world->time += 60;
	ticks(machine, 1);
	g_assert_cmpuint(lf_tqm_world_count(world, "spawn:rats:2:0"), ==, 2);
	g_assert_cmpuint(lf_tqm_world_count(world, "message:popup:1015"), ==, 1);

	/* two kills */
	lf_quest_machine_foe_killed(machine, uid, resource(quest, "rats"));
	ticks(machine, 1);
	g_assert_false(lf_quest_machine_is_task_set(machine, uid, "ratsdead"));
	lf_quest_machine_foe_killed(machine, uid, resource(quest, "rats"));
	ticks(machine, 1);
	g_assert_true(lf_quest_machine_is_task_set(machine, uid, "ratsdead"));
	g_assert_cmpint(lf_quest_machine_get_foe_kills(machine, uid, "rats"), ==, 2);

	/* clicking the giver without the lamp does nothing; with it delivers */
	lf_tqm_world_set_held(world, uid, resource(quest, "lantern"), FALSE);
	g_assert_true(lf_quest_machine_click(machine, uid, resource(quest, "giver")));
	ticks(machine, 1);
	g_assert_false(lf_quest_machine_is_task_set(machine, uid, "delivered"));
	lf_tqm_world_set_held(world, uid, resource(quest, "lantern"), TRUE);
	lf_quest_machine_click(machine, uid, resource(quest, "giver"));
	ticks(machine, 1);
	g_assert_true(lf_quest_machine_is_task_set(machine, uid, "delivered"));
	lf_tqm_world_assert_logged(world, "message:popup:1012:Npc-knight nods.");

	/* the finish: take, reward, start the sub quest, end */
	ticks(machine, 1);
	lf_tqm_world_assert_logged(world, "take:lantern");
	lf_tqm_world_assert_logged(world, "message:quest-complete:1004:Well done, here are Thing-reward coins.");
	lf_tqm_world_assert_logged(world, "give:reward:-:offer");
	g_assert_true(lf_quest_machine_get_success(machine, uid));
	sub = lf_quest_machine_find_quest(machine, "TQSUB");
	g_assert_cmpuint(sub, !=, 0);
	/* finish ran in the tick that delivered the lamp; the sub quest started on the next */
	g_assert_cmpint(lf_quest_machine_get_status(machine, sub), ==, LF_QUEST_STATUS_ACTIVE);
	ticks(machine, 3);
	g_assert_cmpint(lf_quest_machine_get_status(machine, uid), ==, LF_QUEST_STATUS_TOMBSTONED);
	g_assert_false(lf_quest_machine_is_building_site(machine, 100 + (gint)inn, 200, -1));
	lf_tqm_world_assert_logged(world, "ended:TQMAIN");
	lf_tqm_world_assert_logged(world, "talk:rumor:-:-:-:1007");
	g_assert_cmpuint(lf_quest_machine_find_quest(machine, "TQMAIN"), ==, 0);
	/* a finished quest has no journal */
	g_ptr_array_unref(log);
	log = lf_quest_machine_get_log(machine, uid);
	g_assert_cmpuint(log->len, ==, 0);
	/* the persist-until block stopped once finish was set */
	g_assert_cmpuint(lf_tqm_world_count(world, "media:sound:44"), <=, 2);

	/* the sub quest ran in the meantime */
	g_assert_cmpint(lf_quest_machine_get_status(machine, sub), ==, LF_QUEST_STATUS_TOMBSTONED);
	g_assert_true(lf_quest_machine_get_success(machine, sub));

	/* tombstones go after a game week */
	world->time += LF_QUEST_TOMBSTONE_SECONDS + 1;
	ticks(machine, 1);
	g_assert_cmpint(lf_quest_machine_get_status(machine, uid), ==, LF_QUEST_STATUS_NONE);
	g_assert_cmpint(lf_quest_machine_get_status(machine, sub), ==, LF_QUEST_STATUS_NONE);
}

/* a clock that runs out sets its task: the deadline ends the quest unsuccessfully */
static void
test_machine_deadline(void)
{
	g_autoptr(LfTqmWorld) world = NULL;
	g_autoptr(LfQuestMachine) machine = NULL;
	g_autoptr(GError) error = NULL;
	guint64 uid;
	gboolean running;
	gint remaining;
	guint ended;

	world = lf_tqm_world_new();
	machine = new_machine(world);
	ended = 0;
	g_signal_connect_swapped(machine, "quest-ended", G_CALLBACK(bump), &ended);
	uid = lf_quest_machine_start_quest_by_name(machine, "TQMAIN", &error);
	g_assert_no_error(error);
	ticks(machine, 1);
	world->time += 3600;
	ticks(machine, 1);
	g_assert_true(lf_quest_machine_get_clock(machine, uid, "deadline", &running, &remaining));
	g_assert_cmpint(remaining, ==, 86400 - 3600);
	world->time += 86400;
	ticks(machine, 1);
	g_assert_true(lf_quest_machine_is_task_set(machine, uid, "deadline"));
	g_assert_true(lf_quest_machine_get_clock(machine, uid, "deadline", &running, &remaining));
	g_assert_false(running);
	g_assert_cmpint(remaining, ==, 0);
	ticks(machine, 3);
	g_assert_cmpint(lf_quest_machine_get_status(machine, uid), ==, LF_QUEST_STATUS_TOMBSTONED);
	g_assert_false(lf_quest_machine_get_success(machine, uid));
	lf_tqm_world_assert_logged(world, "talk:rumor:-:-:-:1006");
	g_assert_cmpuint(ended, ==, 1);
}

/* "=clock_" shows the set length, or the days left in countdown mode */
static void
test_machine_clock_macro(void)
{
	g_autoptr(LfTqmWorld) world = NULL;
	g_autoptr(LfQuestMachine) machine = NULL;
	g_autoptr(LfQuest) quest = NULL;
	g_autoptr(GError) error = NULL;
	g_auto(GStrv) text = NULL;
	guint64 uid;

	world = lf_tqm_world_new();
	machine = new_machine(world);
	quest = lf_tqm_parse("Quest: TCM\nQRC:\nMessage:  1011\n=wait_ days\n\nQBN:\n"
	                     "Clock _wait_ 3.00:00\n\n\tstart timer _wait_\n");
	uid = lf_quest_machine_start_quest(machine, quest, &error);
	g_assert_no_error(error);
	ticks(machine, 1);
	world->time += 86400 + 43200;
	ticks(machine, 1);
	text = lf_quest_machine_expand_message(machine, uid, 1011, 0);
	g_assert_cmpstr(text[0], ==, "3 days");
	g_strfreev(text);
	lf_quest_machine_set_clocks_as_countdown(machine, TRUE);
	text = lf_quest_machine_expand_message(machine, uid, 1011, 0);
	g_assert_cmpstr(text[0], ==, "2 days");
}

/* builds a quest with tasks a, b, c and a "result" task conditioned by @terms */
static LfQuest *
when_quest(
	const gchar *terms
){
	g_autofree gchar *text = NULL;

	text = g_strdup_printf("Quest: TWHEN\nQRC:\nMessage:  1011\nx\n\nQBN:\n"
	                       "variable _a_\nvariable _b_\nvariable _c_\n\n"
	                       "_result_ task:\n\t%s\n", terms);
	return lf_tqm_parse(text);
}

/* WhenTask's evaluation, term by term, and always-on clearing */
static void
test_machine_when_task(void)
{
	static const struct {
		const gchar *terms;
		gboolean     a, b, c;
		gboolean     expected;
	} cases[] = {
		{ "when _a_", TRUE, FALSE, FALSE, TRUE },
		{ "when _a_", FALSE, FALSE, FALSE, FALSE },
		{ "when not _a_", FALSE, FALSE, FALSE, TRUE },
		{ "when _a_ and _b_", TRUE, TRUE, FALSE, TRUE },
		{ "when _a_ and _b_", TRUE, FALSE, FALSE, FALSE },
		{ "when _a_ and not _b_", TRUE, FALSE, FALSE, TRUE },
		{ "when _a_ or _b_", FALSE, TRUE, FALSE, TRUE },
		{ "when _a_ or _b_", FALSE, FALSE, FALSE, FALSE },
		{ "when _a_ or not _b_", FALSE, FALSE, FALSE, TRUE },
		{ "when _a_ and _b_ or _c_", FALSE, FALSE, TRUE, TRUE },
		{ "when _a_ and _b_ or _c_", TRUE, TRUE, FALSE, TRUE },
		{ "when _a_ and _b_ or _c_", TRUE, FALSE, FALSE, FALSE },
		{ "when _a_ or _b_ and _c_", TRUE, FALSE, TRUE, TRUE },
		{ "when _a_ or _b_ and _c_", TRUE, FALSE, FALSE, FALSE },
		{ "when not _a_ and not _b_ and not _c_", FALSE, FALSE, FALSE, TRUE }
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS(cases); i++) {
		g_autoptr(LfTqmWorld) world = NULL;
		g_autoptr(LfQuestMachine) machine = NULL;
		g_autoptr(LfQuest) quest = NULL;
		g_autoptr(GError) error = NULL;
		guint64 uid;

		world = lf_tqm_world_new();
		machine = new_machine(world);
		quest = when_quest(cases[i].terms);
		uid = lf_quest_machine_start_quest(machine, quest, &error);
		g_assert_no_error(error);
		lf_quest_machine_set_task(machine, uid, "a", cases[i].a);
		lf_quest_machine_set_task(machine, uid, "b", cases[i].b);
		lf_quest_machine_set_task(machine, uid, "c", cases[i].c);
		ticks(machine, 1);
		g_test_message("'%s' with %d %d %d", cases[i].terms, cases[i].a, cases[i].b, cases[i].c);
		g_assert_cmpint(lf_quest_machine_is_task_set(machine, uid, "result"), ==, cases[i].expected);

		/* always-on: the condition clears its task again */
		if (cases[i].expected && g_strcmp0(cases[i].terms, "when _a_") == 0) {
			lf_quest_machine_set_task(machine, uid, "a", FALSE);
			ticks(machine, 1);
			g_assert_false(lf_quest_machine_is_task_set(machine, uid, "result"));
		}
	}
	{
		g_autoptr(LfTqmWorld) world = NULL;
		g_autoptr(LfQuestMachine) machine = NULL;

		world = lf_tqm_world_new();
		machine = new_machine(world);
		g_assert_false(lf_quest_machine_set_task(machine, 99, "a", TRUE));
		g_assert_false(lf_quest_machine_is_task_set(machine, 99, "a"));
	}
}

/*
 * Rearming: an action runs once while its task is set; clearing the
 * task lets it run again, except classes that forbid it (say).
 */
static void
test_machine_rearm(void)
{
	g_autoptr(LfTqmWorld) world = NULL;
	g_autoptr(LfQuestMachine) machine = NULL;
	g_autoptr(LfQuest) quest = NULL;
	g_autoptr(GError) error = NULL;
	guint64 uid;

	world = lf_tqm_world_new();
	machine = new_machine(world);
	quest = lf_tqm_parse("Quest: TRE\nQRC:\nMessage:  1011\nhello\n\nQBN:\n"
	                     "Person _p_ group Innkeeper\n\n"
	                     "variable _go_\n\n"
	                     "_act_ task:\n\twhen _go_\n\tsay 1011\n\tlegal repute 1\n\tmute npc _p_\n");
	uid = lf_quest_machine_start_quest(machine, quest, &error);
	g_assert_no_error(error);
	lf_quest_machine_set_task(machine, uid, "go", TRUE);
	ticks(machine, 3);
	g_assert_cmpuint(lf_tqm_world_count(world, "message:popup:1011"), ==, 1);
	g_assert_cmpuint(lf_tqm_world_count(world, "legal:1"), ==, 1);
	g_assert_cmpuint(lf_quest_machine_get_resource_flags(machine, uid, "p"), ==,
	                 LF_QUEST_RESOURCE_FLAG_MUTED);
	/* a muted person ignores clicks */
	g_assert_false(lf_quest_machine_click(machine, uid, resource(quest, "p")));

	lf_quest_machine_set_task(machine, uid, "go", FALSE);
	ticks(machine, 1);
	g_assert_cmpuint(lf_quest_machine_get_resource_flags(machine, uid, "p"), ==, 0);
	lf_quest_machine_set_task(machine, uid, "go", TRUE);
	ticks(machine, 1);
	g_assert_cmpuint(lf_tqm_world_count(world, "message:popup:1011"), ==, 1);
	g_assert_cmpuint(lf_tqm_world_count(world, "legal:1"), ==, 2);
}

/* clicks last one tick; a person click consumed by a task is released */
static void
test_machine_clicks(void)
{
	g_autoptr(LfTqmWorld) world = NULL;
	g_autoptr(LfQuestMachine) machine = NULL;
	g_autoptr(LfQuest) quest = NULL;
	g_autoptr(GError) error = NULL;
	guint64 uid;

	world = lf_tqm_world_new();
	machine = new_machine(world);
	quest = lf_tqm_parse("Quest: TCL\nQRC:\nMessage:  1011\nhi\n\nQBN:\n"
	                     "Person _p_ group Innkeeper\nItem _i_ letter\nFoe _f_ is Rat\n\n"
	                     "_first_ task:\n\tclicked npc _p_\n\n"
	                     "_second_ task:\n\tclicked npc _p_\n\n"
	                     "_paid_ task:\n\tclicked _p_ and at least 150 gold otherwise do _broke_\n\n"
	                     "variable _broke_\n\n"
	                     "_item_ task:\n\tclicked item _i_ say 1011\n\n"
	                     "_foe_ task:\n\tclicked foe _f_\n");
	uid = lf_quest_machine_start_quest(machine, quest, &error);
	g_assert_no_error(error);
	ticks(machine, 1);
	lf_quest_machine_click(machine, uid, resource(quest, "p"));
	ticks(machine, 1);
	/* the first task owns the click, the second does not see it */
	g_assert_true(lf_quest_machine_is_task_set(machine, uid, "first"));
	g_assert_false(lf_quest_machine_is_task_set(machine, uid, "second"));
	/* the gold demand failed (100 < 150) */
	g_assert_false(lf_quest_machine_is_task_set(machine, uid, "paid"));
	g_assert_cmpint(world->gold, ==, 100);
	ticks(machine, 1);
	g_assert_false(lf_quest_machine_is_task_set(machine, uid, "second"));

	lf_quest_machine_click(machine, uid, resource(quest, "i"));
	lf_quest_machine_click(machine, uid, resource(quest, "f"));
	ticks(machine, 1);
	g_assert_true(lf_quest_machine_is_task_set(machine, uid, "item"));
	g_assert_true(lf_quest_machine_is_task_set(machine, uid, "foe"));
	lf_tqm_world_assert_logged(world, "message:popup:1011:hi");
	g_assert_false(lf_quest_machine_click(machine, uid, 99));
	g_assert_false(lf_quest_machine_click(machine, 99, 0));
}

/* paying for a click: the gold goes, otherwise the other task starts */
static void
test_machine_gold(void)
{
	g_autoptr(LfTqmWorld) world = NULL;
	g_autoptr(LfQuestMachine) machine = NULL;
	g_autoptr(LfQuest) quest = NULL;
	g_autoptr(GError) error = NULL;
	guint64 uid;

	world = lf_tqm_world_new();
	machine = new_machine(world);
	quest = lf_tqm_parse("Quest: TGO\nQRC:\nMessage:  1011\nhi\n\nQBN:\n"
	                     "Person _p_ group Innkeeper\nItem _coins_ gold range 7 to 7\n\n"
	                     "\tget item _coins_\n\n"
	                     "_paid_ task:\n\tclicked _p_ and at least 50 gold otherwise do _broke_\n\n"
	                     "variable _broke_\nvariable _flag1_\nvariable _flag2_\n\n"
	                     "_pay_ task:\n\twhen _paid_\n\tpay 500 gold do _flag1_ otherwise do _flag2_\n");
	uid = lf_quest_machine_start_quest(machine, quest, &error);
	g_assert_no_error(error);
	ticks(machine, 1);
	g_assert_cmpint(world->gold, ==, 107);
	lf_tqm_world_assert_logged(world, "message:hud:0:You receive 7 gold pieces.");
	lf_quest_machine_click(machine, uid, resource(quest, "p"));
	ticks(machine, 2);
	g_assert_true(lf_quest_machine_is_task_set(machine, uid, "paid"));
	g_assert_cmpint(world->gold, ==, 57);
	g_assert_true(lf_quest_machine_is_task_set(machine, uid, "flag2"));
	g_assert_false(lf_quest_machine_is_task_set(machine, uid, "flag1"));
	g_assert_false(lf_quest_machine_is_task_set(machine, uid, "broke"));
}

/*
 * Every handler with the scripted world: the all-actions quest runs its
 * start-up block to "end quest", the condition task is evaluated each
 * tick, and the world sees the requests.
 */
static void
test_machine_every_handler(void)
{
	g_autoptr(LfTqmWorld) world = NULL;
	g_autoptr(LfQuestMachine) machine = NULL;
	g_autoptr(GError) error = NULL;
	static const gchar * const expected[] = {
		"message:popup:1011:Alpha.", "message:note:1012",
		"media:video:4", "place:npc:Npc-npc:-1", "place:npc:Site-spot:1",
		"place:thing:Site-spot:-1", "place:beast:Site-keep:-1", "give:thing:-:notify",
		"give:thing:beast:silently", "take:thing", "flags:npc:1", "flags:npc:0",
		"face:add:npc", "face:drop:npc", "face:add:beast", "face:drop:beast",
		"flags:npc:8", "talk:add-questor:-:npc", "talk:drop-questor:-:npc",
		"reputation:77:5", "reveal:Site-keep:1", "foe:restrain:beast",
		"flags:thing:32", "teleport:Site-keep:-1", "teleport:Site-keep:2",
		"talk:dialog-link:spot:npc:thing", "talk:add-dialog:-:npc:-",
		"message:rumor:1012", "talk:rumor:-:-:-:1012", "effect:disease:3:Test_Pox",
		"effect:cure-disease:3", "effect:cure-vampirism", "effect:cure-lycanthropy",
		"foe:cast-spell:beast:12", "foe:cast-spell:beast:-1", "foe:remove:beast",
		"legal:-3", "flags:npc:2", "flags:lord:5", "effect:world-update:0:worldupdate",
		"effect:enemies-hostile", "foe:kill:beast", "foe:infighting:beast:1",
		"foe:team:beast:3", "media:song:-1:song_test", "effect:crime:0:Trespassing",
		"effect:city-guards:1", "effect:train-skill:1:Etiquette", "prompt:1:1011:1,2,3",
		"prompt:2:1012:0,1", "message:popup:1012:Beta.", "ended:TQALL"
	};
	guint64 uid;
	guint i;

	world = lf_tqm_world_new();
	world->environment[LF_QUEST_ENVIRONMENT_SEASON] = 3;
	machine = new_machine(world);
	uid = lf_quest_machine_start_quest_by_name(machine, "TQALL", &error);
	g_assert_no_error(error);
	lf_quest_machine_location_entered(machine, 1);
	lf_quest_machine_npc_clicked(machine, 500);
	lf_quest_machine_spell_cast(machine, 12, "Flame");
	ticks(machine, 6);
	for (i = 0; i < G_N_ELEMENTS(expected); i++)
		lf_tqm_world_assert_logged(world, expected[i]);
	g_assert_cmpint(lf_quest_machine_get_status(machine, uid), ==, LF_QUEST_STATUS_TOMBSTONED);
	g_assert_cmpint(world->gold, ==, 100 - 10 + lf_quest_machine_get_binding(machine, uid, "coins")->gold);
}

/* each condition alone, against the scripted world */
static void
test_machine_conditions(void)
{
	static const struct {
		const gchar *line;
		const gchar *declarations;
	} cases[] = {
		{ "when pc enters village", "" },
		{ "when pc exits village", "" },
		{ "when Sir_Testalot is available", "" },
		{ "when repute with Sir_Testalot is at least 10", "" },
		{ "when skill Etiquette is at least 20", "" },
		{ "when attribute Luck is at least 30", "" },
		{ "level 3 completed", "" },
		{ "daily from 06:00 to 18:00", "" },
		{ "season winter", "" },
		{ "weather rain", "" },
		{ "climate base temperate", "" },
		{ "injured _f_", "Foe _f_ is Rat\n" },
		{ "dropped _i_ at _s_", "Item _i_ letter\nPlace _s_ remote tavern\n" },
		{ "cast Test_Light spell do _done_", "" },
		{ "cast Flame effect do _done_", "" },
		{ "_i_ used do _done_", "Item _i_ letter\n" },
		{ "have _i_ set _done_", "Item _i_ letter\n" },
		{ "repute with _p_ exceeds 3 do _done_", "Person _p_ faction The_Watch\n" }
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS(cases); i++) {
		g_autoptr(LfTqmWorld) world = NULL;
		g_autoptr(LfQuestMachine) machine = NULL;
		g_autoptr(LfQuest) quest = NULL;
		g_autoptr(GError) error = NULL;
		g_autofree gchar *text = NULL;
		gboolean is_action;
		const gchar *target;
		guint64 uid;

		text = g_strdup_printf("Quest: TC\nQRC:\nMessage:  1011\nx\n\nQBN:\n%s\n"
		                       "variable _done_\n\n_cond_ task:\n\t%s\n",
		                       cases[i].declarations, cases[i].line);
		/* the do/set forms are actions: give them a running task */
		is_action = strstr(cases[i].line, " do ") != NULL || strstr(cases[i].line, " set ") != NULL;
		if (is_action) {
			g_free(text);
			text = g_strdup_printf("Quest: TC\nQRC:\nMessage:  1011\nx\n\nQBN:\n%s\n"
			                       "\t%s\n\nvariable _done_\n",
			                       cases[i].declarations, cases[i].line);
		}
		target = is_action ? "done" : "cond";
		g_test_message("condition: %s", cases[i].line);
		world = lf_tqm_world_new();
		world->level = 2;
		world->skills[LF_SKILL_ETIQUETTE] = 19;
		world->attributes[LF_ATTRIBUTE_LUCK] = 29;
		world->time = 10 * 86400 + 3 * 3600;
		machine = new_machine(world);
		quest = lf_tqm_parse(text);
		uid = lf_quest_machine_start_quest(machine, quest, &error);
		g_assert_no_error(error);
		ticks(machine, 2);
		g_assert_false(lf_quest_machine_is_task_set(machine, uid, target));

		/* make it true */
		world->level = 3;
		world->skills[LF_SKILL_ETIQUETTE] = 20;
		world->attributes[LF_ATTRIBUTE_LUCK] = 30;
		world->time = 10 * 86400 + 12 * 3600;
		world->environment[LF_QUEST_ENVIRONMENT_SEASON] = 3;
		world->environment[LF_QUEST_ENVIRONMENT_WEATHER] = 4;
		world->environment[LF_QUEST_ENVIRONMENT_CLIMATE_BASE] = 2;
		g_hash_table_insert(world->reputation, GINT_TO_POINTER(500), GINT_TO_POINTER(10));
		g_hash_table_insert(world->reputation, GINT_TO_POINTER(77), GINT_TO_POINTER(3));
		if (g_str_has_prefix(cases[i].line, "when pc exits")) {
			lf_quest_machine_location_entered(machine, 1);
			lf_quest_machine_location_exited(machine);
		} else {
			lf_quest_machine_location_entered(machine, 1);
		}
		lf_quest_machine_npc_clicked(machine, 500);
		lf_quest_machine_spell_cast(machine, 12, "Flame");
		if (lf_quest_find_resource(quest, "f") >= 0)
			lf_quest_machine_foe_injured(machine, uid, resource(quest, "f"));
		if (lf_quest_find_resource(quest, "i") >= 0) {
			lf_tqm_world_set_held(world, uid, resource(quest, "i"), TRUE);
			lf_quest_machine_item_used(machine, uid, resource(quest, "i"));
		}
		if (lf_quest_find_resource(quest, "s") >= 0) {
			lf_tqm_world_go_to_place(world, resource(quest, "s"));
			ticks(machine, 1);
			g_assert_true(lf_quest_machine_item_dropped(machine, uid, resource(quest, "i")));
		}
		ticks(machine, 1);
		g_assert_true(lf_quest_machine_is_task_set(machine, uid, target));
	}
}

/* save half-way, restore into a fresh machine, and both continue alike */
static void
test_machine_save_restore(void)
{
	g_autoptr(LfTqmWorld) world_a = NULL;
	g_autoptr(LfTqmWorld) world_b = NULL;
	g_autoptr(LfQuestMachine) a = NULL;
	g_autoptr(LfQuestMachine) b = NULL;
	g_autoptr(GVariant) saved = NULL;
	g_autoptr(GVariant) final_a = NULL;
	g_autoptr(GVariant) final_b = NULL;
	g_autoptr(GVariant) restored = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree guint *prompts = NULL;
	guint64 uid;
	guint step;
	guint n_prompts;

	world_a = lf_tqm_world_new();
	a = new_machine(world_a);
	uid = lf_quest_machine_start_quest_by_name(a, "TQMAIN", &error);
	g_assert_no_error(error);
	ticks(a, 1);
	lf_tqm_world_go_to_place(world_a, resource(lf_quest_machine_get_quest(a, uid), "inn"));
	ticks(a, 1);
	world_a->time += 120;
	ticks(a, 2);
	lf_quest_machine_foe_killed(a, uid, resource(lf_quest_machine_get_quest(a, uid), "rats"));
	saved = lf_quest_machine_save_state(a);
	{
		g_autofree gchar *text = NULL;

		text = g_variant_print(saved, FALSE);
		g_test_message("%s", text);
	}

	/* a second world in the same state */
	world_b = lf_tqm_world_new();
	world_b->time = world_a->time;
	lf_tqm_world_go_to_place(world_b, resource(lf_quest_machine_get_quest(a, uid), "inn"));
	lf_tqm_world_set_held(world_b, uid, resource(lf_quest_machine_get_quest(a, uid), "lantern"), TRUE);
	b = new_machine(world_b);
	lf_quest_machine_set_seed(b, 999);
	g_assert_true(lf_quest_machine_restore_state(b, saved, &error));
	g_assert_no_error(error);
	restored = lf_quest_machine_save_state(b);
	g_assert_true(g_variant_equal(saved, restored));
	/* M24: the restored run is bound: its site is a house the player
	 * may enter (a quest's house stayed locked after every load) */
	{
		gint inn = (gint)resource(lf_quest_machine_get_quest(b, uid), "inn");

		g_assert_true(lf_quest_machine_is_building_site(a, 100 + inn, 200, -1));
		g_assert_true(lf_quest_machine_is_building_site(b, 100 + inn, 200, -1));
	}
	prompts = lf_quest_machine_get_pending_prompts(b, &n_prompts);
	g_assert_cmpuint(n_prompts, ==, 1);
	g_assert_cmpuint(prompts[0], ==, 1);

	/* the same events to both */
	for (step = 0; step < 40; step++) {
		LfQuestMachine *m[2];
		LfTqmWorld *w[2];
		guint k;

		m[0] = a;
		m[1] = b;
		w[0] = world_a;
		w[1] = world_b;
		for (k = 0; k < 2; k++) {
			LfQuest *quest;

			quest = lf_quest_machine_get_quest(m[k], uid);
			w[k]->time += 30;
			if (step == 2)
				lf_quest_machine_answer_prompt(m[k], 1, 0);
			if (step == 10 || step == 14)
				lf_quest_machine_foe_killed(m[k], uid, resource(quest, "rats"));
			if (step == 20)
				lf_quest_machine_click(m[k], uid, resource(quest, "giver"));
			lf_quest_machine_tick(m[k]);
		}
	}
	final_a = lf_quest_machine_save_state(a);
	final_b = lf_quest_machine_save_state(b);
	g_assert_true(g_variant_equal(final_a, final_b));
	g_assert_cmpint(lf_quest_machine_get_status(a, uid), ==, lf_quest_machine_get_status(b, uid));
	g_assert_cmpint(lf_quest_machine_get_status(a, uid), ==, LF_QUEST_STATUS_TOMBSTONED);
	g_assert_true(lf_quest_machine_get_success(b, uid));
}

/* bad saves fail and leave the machine as it was */
static void
test_machine_restore_errors(void)
{
	g_autoptr(LfTqmWorld) world = NULL;
	g_autoptr(LfQuestMachine) machine = NULL;
	g_autoptr(GVariant) good = NULL;
	g_autoptr(GVariant) before = NULL;
	g_autoptr(GVariant) after = NULL;
	g_autoptr(GError) error = NULL;
	GVariantBuilder builder;
	GVariant *bad;
	guint64 uid;

	world = lf_tqm_world_new();
	machine = new_machine(world);
	uid = lf_quest_machine_start_quest_by_name(machine, "TQSUB", &error);
	g_assert_no_error(error);
	good = lf_quest_machine_save_state(machine);
	before = lf_quest_machine_save_state(machine);

	bad = g_variant_ref_sink(g_variant_new_string("nope"));
	g_assert_false(lf_quest_machine_restore_state(machine, bad, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_variant_unref(bad);

	g_variant_builder_init(&builder, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add(&builder, "{sv}", "version", g_variant_new_uint32(99));
	bad = g_variant_ref_sink(g_variant_builder_end(&builder));
	g_assert_false(lf_quest_machine_restore_state(machine, bad, &error));
	g_clear_error(&error);
	g_variant_unref(bad);

	/* a quest the loader no longer has */
	lf_quest_machine_set_loader(machine, NULL, NULL, NULL);
	g_assert_false(lf_quest_machine_restore_state(machine, good, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	after = lf_quest_machine_save_state(machine);
	g_assert_true(g_variant_equal(before, after));
	g_clear_pointer(&after, g_variant_unref);

	/* a quest whose shape changed */
	lf_quest_machine_set_loader(machine, lf_tqm_loader, NULL, NULL);
	{
		g_autofree gchar *text = NULL;
		g_autoptr(GVariant) other = NULL;
		g_autoptr(LfQuestMachine) m2 = NULL;
		g_autoptr(LfQuest) all = NULL;

		m2 = new_machine(world);
		all = lf_tqm_parse(lf_tqm_quest_all_actions);
		lf_quest_machine_start_quest(m2, all, &error);
		g_assert_no_error(error);
		other = lf_quest_machine_save_state(m2);
		text = g_variant_print(other, TRUE);
		/* rename the saved quest so the loader returns another one */
		g_assert_nonnull(strstr(text, "'TQALL'"));
		memcpy(strstr(text, "'TQALL'"), "'TQSUB'", 7);
		g_clear_pointer(&other, g_variant_unref);
		other = g_variant_parse(NULL, text, NULL, NULL, &error);
		g_assert_no_error(error);
		g_assert_false(lf_quest_machine_restore_state(machine, other, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
		g_clear_error(&error);
	}
	after = lf_quest_machine_save_state(machine);
	g_assert_true(g_variant_equal(before, after));
	g_assert_cmpint(lf_quest_machine_get_status(machine, uid), ==, LF_QUEST_STATUS_ACTIVE);
}

/* starting: binding errors, scheduling, the loader, the tick rate */
static void
test_machine_start(void)
{
	g_autoptr(LfTqmWorld) world = NULL;
	g_autoptr(LfQuestMachine) machine = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(LfQuest) quest = NULL;
	guint64 uid;
	guint64 *uids;
	guint n;

	world = lf_tqm_world_new();
	machine = new_machine(world);
	g_assert_true(lf_quest_machine_get_world(machine) == LF_QUEST_WORLD(world));
	quest = lf_tqm_parse(lf_tqm_quest_main);

	world->fail_bind = TRUE;
	g_assert_cmpuint(lf_quest_machine_start_quest(machine, quest, &error), ==, 0);
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	uid = lf_quest_machine_schedule_quest(machine, quest);
	g_assert_cmpint(lf_quest_machine_get_status(machine, uid), ==, LF_QUEST_STATUS_SCHEDULED);
	g_test_expect_message(G_LOG_DOMAIN, G_LOG_LEVEL_WARNING, "*will not start*");
	ticks(machine, 1);
	g_test_assert_expected_messages();
	g_assert_cmpint(lf_quest_machine_get_status(machine, uid), ==, LF_QUEST_STATUS_NONE);
	world->fail_bind = FALSE;

	g_assert_cmpuint(lf_quest_machine_start_quest_by_name(machine, "NOPE", &error), ==, 0);
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);

	uid = lf_quest_machine_schedule_quest(machine, quest);
	g_assert_cmpuint(lf_quest_machine_update(machine, 0.05), ==, 0);
	g_assert_cmpuint(lf_quest_machine_update(machine, 0.06), ==, 1);
	g_assert_cmpint(lf_quest_machine_get_status(machine, uid), ==, LF_QUEST_STATUS_ACTIVE);
	g_assert_cmpuint(lf_quest_machine_update(machine, 0.25), ==, 2);
	g_assert_cmpuint(lf_quest_machine_update(machine, 100.0), ==, LF_QUEST_MACHINE_TICKS_PER_SECOND);
	g_assert_cmpuint(lf_quest_machine_update(machine, 0.0), ==, 0);

	uids = lf_quest_machine_get_quest_uids(machine, &n);
	g_assert_cmpuint(n, ==, 1);
	g_assert_cmpuint(uids[0], ==, uid);
	g_free(uids);

	/* forcing the end */
	g_assert_true(lf_quest_machine_end_quest(machine, uid));
	ticks(machine, 3);
	g_assert_cmpint(lf_quest_machine_get_status(machine, uid), ==, LF_QUEST_STATUS_TOMBSTONED);
	g_assert_false(lf_quest_machine_end_quest(machine, uid));
	g_assert_false(lf_quest_machine_end_quest(machine, 4242));

	/* globals in range */
	lf_quest_machine_set_global(machine, 63, TRUE);
	g_assert_true(lf_quest_machine_get_global(machine, 63));
}

/* journal steps: added in order, replaced in place, removed */
static void
test_machine_journal(void)
{
	g_autoptr(LfTqmWorld) world = NULL;
	g_autoptr(LfQuestMachine) machine = NULL;
	g_autoptr(LfQuest) quest = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(GPtrArray) log = NULL;
	guint64 uid;
	guint changes;

	world = lf_tqm_world_new();
	machine = new_machine(world);
	quest = lf_tqm_parse("Quest: TJ\nQRC:\nMessage:  1011\none\n\nMessage:  1012\ntwo\n\n"
	                     "Message:  1013\nthree\n\nQBN:\n"
	                     "\tlog 1011 step 0\n\tlog 1012 step 1\n\tlog 1013 step 0\n\tremove log step 1\n");
	changes = 0;
	g_signal_connect_swapped(machine, "journal-changed", G_CALLBACK(bump), &changes);
	uid = lf_quest_machine_start_quest(machine, quest, &error);
	g_assert_no_error(error);
	ticks(machine, 1);
	log = lf_quest_machine_get_log(machine, 0);
	g_assert_cmpuint(log->len, ==, 1);
	g_assert_cmpuint(((LfQuestLogEntry *)g_ptr_array_index(log, 0))->step, ==, 0);
	g_assert_cmpstr(((LfQuestLogEntry *)g_ptr_array_index(log, 0))->lines[0], ==, "three");
	g_assert_cmpstr(((LfQuestLogEntry *)g_ptr_array_index(log, 0))->quest, ==, "TJ");
	g_assert_cmpuint(((LfQuestLogEntry *)g_ptr_array_index(log, 0))->uid, ==, uid);
	{
		g_autoptr(LfQuestLogEntry) copy = NULL;

		copy = lf_quest_log_entry_copy((LfQuestLogEntry *)g_ptr_array_index(log, 0));
		g_assert_cmpstr(copy->lines[0], ==, "three");
	}
	/* add, add, replace, remove */
	g_assert_cmpuint(changes, ==, 4);
}

/* a global-var task and the machine's globals are one value */
static void
test_machine_globals(void)
{
	g_autoptr(LfTqmWorld) world = NULL;
	g_autoptr(LfQuestMachine) machine = NULL;
	g_autoptr(LfQuest) quest = NULL;
	g_autoptr(GError) error = NULL;
	guint64 uid;

	world = lf_tqm_world_new();
	machine = new_machine(world);
	quest = lf_tqm_parse("Quest: TG\nQRC:\nMessage:  1011\nx\n\nQBN:\n"
	                     "TestFlagA _ga_\n\n_seen_ task:\n\twhen _ga_\n\tunset _seen_\n");
	uid = lf_quest_machine_start_quest(machine, quest, &error);
	g_assert_no_error(error);
	ticks(machine, 1);
	g_assert_false(lf_quest_machine_is_task_set(machine, uid, "seen"));
	lf_quest_machine_set_global(machine, 0, TRUE);
	g_assert_true(lf_quest_machine_is_task_set(machine, uid, "ga"));
	ticks(machine, 1);
	/* "unset" dropped the task for good */
	g_assert_false(lf_quest_machine_is_task_set(machine, uid, "seen"));
	ticks(machine, 2);
	g_assert_false(lf_quest_machine_is_task_set(machine, uid, "seen"));
	lf_quest_machine_set_task(machine, uid, "ga", FALSE);
	g_assert_false(lf_quest_machine_get_global(machine, 0));
}

/* run quest waits for the child; give pc nothing still succeeds */
static void
test_machine_run_quest(void)
{
	g_autoptr(LfTqmWorld) world = NULL;
	g_autoptr(LfQuestMachine) machine = NULL;
	g_autoptr(LfQuest) quest = NULL;
	g_autoptr(GError) error = NULL;
	guint64 uid;

	world = lf_tqm_world_new();
	machine = new_machine(world);
	quest = lf_tqm_parse("Quest: TR\nQRC:\nMessage:  1011\nx\n\nQBN:\n"
	                     "\trun quest TQSUB then _won_ or _lost_\n\n"
	                     "variable _won_\nvariable _lost_\n\n"
	                     "_after_ task:\n\twhen _won_\n\tgive pc nothing\n\tend quest\n");
	uid = lf_quest_machine_start_quest(machine, quest, &error);
	g_assert_no_error(error);
	ticks(machine, 2);
	g_assert_false(lf_quest_machine_is_task_set(machine, uid, "won"));
	ticks(machine, 5);
	g_assert_true(lf_quest_machine_is_task_set(machine, uid, "won") ||
	              lf_quest_machine_get_status(machine, uid) == LF_QUEST_STATUS_TOMBSTONED);
	ticks(machine, 4);
	g_assert_cmpint(lf_quest_machine_get_status(machine, uid), ==, LF_QUEST_STATUS_TOMBSTONED);
	g_assert_true(lf_quest_machine_get_success(machine, uid));

	/* a child that cannot load fails at once */
	g_clear_object(&quest);
	quest = lf_tqm_parse("Quest: TR2\nQRC:\nMessage:  1011\nx\n\nQBN:\n"
	                     "\trun quest NOSUCH then _won_ or _lost_\n\nvariable _won_\nvariable _lost_\n");
	g_test_expect_message(G_LOG_DOMAIN, G_LOG_LEVEL_WARNING, "*cannot start NOSUCH*");
	uid = lf_quest_machine_start_quest(machine, quest, &error);
	ticks(machine, 1);
	g_test_assert_expected_messages();
	g_assert_true(lf_quest_machine_is_task_set(machine, uid, "lost"));
}

/* --- the library --- */

static gchar *
make_library_tree(void)
{
	g_autoptr(GError) error = NULL;
	g_autofree gchar *arena2 = NULL;
	g_autofree gchar *quests = NULL;
	g_autofree gchar *tables = NULL;
	g_autofree gchar *path = NULL;
	g_autoptr(GBytes) qbn = NULL;
	g_autoptr(GBytes) qrc = NULL;
	gchar *root;

	root = g_dir_make_tmp("lf-quest-lib-XXXXXX", &error);
	g_assert_no_error(error);
	arena2 = g_build_filename(root, "ARENA2", NULL);
	quests = g_build_filename(root, "dfu", "StreamingAssets", "Quests", NULL);
	tables = g_build_filename(root, "dfu", "StreamingAssets", "Tables", NULL);
	g_assert_cmpint(g_mkdir_with_parents(arena2, 0700), ==, 0);
	g_assert_cmpint(g_mkdir_with_parents(quests, 0700), ==, 0);
	g_assert_cmpint(g_mkdir_with_parents(tables, 0700), ==, 0);
	lf_tqm_write_tables(tables);

	qbn = lf_tq_qbn(TRUE, LF_TQ_CORRUPT_NONE);
	qrc = lf_tq_qrc();
	path = g_build_filename(arena2, "TQFIX.QBN", NULL);
	g_assert_true(g_file_set_contents(path, g_bytes_get_data(qbn, NULL), (gssize)g_bytes_get_size(qbn), &error));
	g_free(path);
	path = g_build_filename(arena2, "tqfix.qrc", NULL);
	g_assert_true(g_file_set_contents(path, g_bytes_get_data(qrc, NULL), (gssize)g_bytes_get_size(qrc), &error));
	g_free(path);
	path = g_build_filename(arena2, "TQSUB.QBN", NULL);
	g_assert_true(g_file_set_contents(path, g_bytes_get_data(qbn, NULL), (gssize)g_bytes_get_size(qbn), &error));
	g_free(path);
	path = g_build_filename(quests, "TQMAIN.txt", NULL);
	g_assert_true(g_file_set_contents(path, lf_tqm_quest_main, -1, &error));
	g_free(path);
	path = g_build_filename(quests, "TQSUB.txt", NULL);
	g_assert_true(g_file_set_contents(path, lf_tqm_quest_sub, -1, &error));
	return root;
}

static void
remove_tree(const gchar *path)
{
	g_autoptr(GDir) dir = NULL;
	const gchar *entry;

	dir = g_dir_open(path, 0, NULL);
	while (dir != NULL && (entry = g_dir_read_name(dir)) != NULL) {
		g_autofree gchar *child = NULL;

		child = g_build_filename(path, entry, NULL);
		if (g_file_test(child, G_FILE_TEST_IS_DIR))
			remove_tree(child);
		else
			g_unlink(child);
	}
	g_rmdir(path);
}

static void
test_library(void)
{
	g_autofree gchar *root = NULL;
	g_autofree gchar *arena2 = NULL;
	g_autofree gchar *dfu = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(LfQuestLibrary) qbn = NULL;
	g_autoptr(LfQuestLibrary) text = NULL;
	g_autoptr(LfQuestLibrary) both = NULL;
	g_autoptr(LfQuest) quest = NULL;
	g_autoptr(LfQuest) again = NULL;
	g_autoptr(LfTqmWorld) world = NULL;
	g_autoptr(LfQuestMachine) machine = NULL;
	g_auto(GStrv) names = NULL;

	root = make_library_tree();
	arena2 = g_build_filename(root, "ARENA2", NULL);
	dfu = g_build_filename(root, "dfu", NULL);

	/* configuration errors */
	g_assert_null(lf_quest_library_new(NULL, NULL, LF_QUEST_SOURCE_MODE_QBN, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_CONFIG);
	g_clear_error(&error);
	g_assert_null(lf_quest_library_new(arena2, NULL, LF_QUEST_SOURCE_MODE_DFU, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_CONFIG);
	g_clear_error(&error);
	g_assert_null(lf_quest_library_new(arena2, arena2, LF_QUEST_SOURCE_MODE_QBN_DFU_OVERRIDE, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_CONFIG);
	g_clear_error(&error);

	/* classic only */
	qbn = lf_quest_library_new(arena2, NULL, LF_QUEST_SOURCE_MODE_QBN, &error);
	g_assert_no_error(error);
	g_assert_null(lf_quest_library_get_tables(qbn));
	g_assert_cmpint(lf_quest_library_get_mode(qbn), ==, LF_QUEST_SOURCE_MODE_QBN);
	g_assert_true(lf_quest_library_has(qbn, "tqfix"));
	g_assert_false(lf_quest_library_has(qbn, "TQMAIN"));
	quest = lf_quest_library_load(qbn, "tqfix", &error);
	g_assert_no_error(error);
	g_assert_cmpint(lf_quest_get_source(quest), ==, LF_QUEST_SOURCE_QBN);
	g_assert_cmpuint(lf_quest_get_message_count(quest), ==, 4);
	again = lf_quest_library_load(qbn, "TQFIX", &error);
	g_assert_true(again == quest);
	g_assert_null(lf_quest_library_load(qbn, "TQMAIN", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	names = lf_quest_library_list(qbn);
	g_assert_cmpuint(g_strv_length(names), ==, 2);
	g_assert_cmpstr(names[0], ==, "TQFIX");
	g_clear_pointer(&names, g_strfreev);

	/* text only: the tables come from the install */
	text = lf_quest_library_new(NULL, dfu, LF_QUEST_SOURCE_MODE_DFU, &error);
	g_assert_no_error(error);
	g_assert_nonnull(lf_quest_library_get_tables(text));
	g_assert_false(lf_quest_library_has(text, "TQFIX"));
	g_clear_object(&quest);
	quest = lf_quest_library_load(text, "tqmain", &error);
	g_assert_no_error(error);
	g_assert_cmpint(lf_quest_get_source(quest), ==, LF_QUEST_SOURCE_DFU);
	names = lf_quest_library_list(text);
	g_assert_cmpuint(g_strv_length(names), ==, 2);
	g_clear_pointer(&names, g_strfreev);

	/* classic with text overriding: TQSUB exists in both, the text wins */
	both = lf_quest_library_new(arena2, dfu, LF_QUEST_SOURCE_MODE_QBN_DFU_OVERRIDE, &error);
	g_assert_no_error(error);
	g_clear_object(&quest);
	quest = lf_quest_library_load(both, "TQSUB", &error);
	g_assert_no_error(error);
	g_assert_cmpint(lf_quest_get_source(quest), ==, LF_QUEST_SOURCE_DFU);
	g_clear_object(&quest);
	quest = lf_quest_library_load(both, "TQFIX", &error);
	g_assert_cmpint(lf_quest_get_source(quest), ==, LF_QUEST_SOURCE_QBN);
	names = lf_quest_library_list(both);
	g_assert_cmpuint(g_strv_length(names), ==, 3);

	/* as a machine's loader */
	world = lf_tqm_world_new();
	machine = lf_quest_machine_new(LF_QUEST_WORLD(world));
	lf_quest_library_attach(both, machine);
	g_assert_cmpuint(lf_quest_machine_start_quest_by_name(machine, "TQMAIN", &error), !=, 0);
	g_assert_no_error(error);

	remove_tree(root);
}

/* --- the session world --- */

/*
 * The session world on a synthetic new game: time from the world clock,
 * gold through the player, gold rewards into the purse, foes spawned by
 * the entity manager and their deaths reported back as kills.
 */
static void
test_session_world(void)
{
	LfTsWorld ts;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(LfQuestSessionWorld) world = NULL;
	g_autoptr(LfQuestMachine) machine = NULL;
	g_autoptr(LfQuest) quest = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(LfNewGameOptions) options = NULL;
	LfEnemyCatalog *catalog;
	LfEntity *player;
	const gint *ids;
	guint n_ids;
	guint64 uid;
	guint64 foe_uid;
	guint foe;
	gint gold = 0;
	LfQuestResource r;
	LfQuestArg args[LF_QUEST_MAX_PARAMS];
	gint t_start;
	gint t_dead;
	guint i;

	lf_ts_world_setup(&ts);
	lf_tm_add_m3_data(ts.arena2);
	session = lf_ts_world_new_session(&ts);
	options = lf_new_game_options_new_from_config(ts.config);
	options->cell_x = LF_TS_DUNGEON_X;
	options->cell_y = LF_TS_DUNGEON_Y;
	g_assert_true(lf_new_game_start(session, options, &error));
	g_assert_no_error(error);

	world = lf_quest_session_world_new(session);
	g_assert_true(lf_quest_session_world_get_session(world) == session);
	g_assert_cmpuint(lf_quest_world_get_time(LF_QUEST_WORLD(world)), ==,
	                 lf_world_time_to_seconds(lf_session_get_world_time(session)));
	player = LF_ENTITY(lf_session_get_player(session));
	g_assert_nonnull(player);
	lf_quest_world_set_player_gold(LF_QUEST_WORLD(world), 33);
	g_assert_cmpint(lf_entity_get_gold(player), ==, 33);
	g_assert_cmpint(lf_quest_world_get_player_level(LF_QUEST_WORLD(world)), ==, lf_entity_get_level(player));
	g_assert_cmpint(lf_quest_world_get_environment(LF_QUEST_WORLD(world), LF_QUEST_ENVIRONMENT_SEASON), >=, 0);
	g_assert_false(lf_quest_world_is_player_in_town(LF_QUEST_WORLD(world)));
	lf_quest_world_change_reputation(LF_QUEST_WORLD(world), 40, 5);
	g_assert_cmpint(lf_quest_world_get_reputation(LF_QUEST_WORLD(world), 40), ==, 5);

	/* a quest: spawn one enemy, reward gold when it dies */
	catalog = lf_session_get_enemies(session);
	ids = catalog != NULL ? lf_enemy_catalog_get_ids(catalog, &n_ids) : NULL;
	quest = lf_quest_new("TSESSION", LF_QUEST_SOURCE_BUILDER);
	lf_quest_resource_init(&r, LF_QUEST_RESOURCE_FOE, "beast");
	r.foe_type = ids != NULL && n_ids > 0 ? ids[0] : 0;
	r.foe_count = 1;
	foe = (guint)lf_quest_add_resource(quest, &r, &error);
	lf_quest_resource_init(&r, LF_QUEST_RESOURCE_ITEM, "purse");
	r.item_kind = LF_QUEST_ITEM_GOLD;
	r.gold_min = 25;
	r.gold_max = 25;
	lf_quest_add_resource(quest, &r, &error);
	g_assert_no_error(error);
	t_start = lf_quest_add_task(quest, "startup", LF_QUEST_TASK_HEADLESS, -1, &error);
	t_dead = lf_quest_add_task(quest, "dead", LF_QUEST_TASK_STANDARD, -1, &error);
	lf_quest_arg_resource(&args[0], LF_QUEST_ARG_FOE, foe);
	lf_quest_arg_int(&args[1], 0);
	lf_quest_arg_int(&args[2], 1);
	lf_quest_arg_int(&args[3], 100);
	lf_quest_arg_int(&args[4], 0);
	lf_quest_add_action(quest, (guint)t_start, LF_QUEST_OP_CREATE_FOE, 0, args, 5, &error);
	lf_quest_arg_resource(&args[0], LF_QUEST_ARG_FOE, foe);
	lf_quest_arg_int(&args[1], 1);
	lf_quest_add_action(quest, (guint)t_dead, LF_QUEST_OP_KILLED_FOE, 0, args, 2, &error);
	lf_quest_arg_resource(&args[0], LF_QUEST_ARG_ITEM, 1);
	lf_quest_arg_int(&args[1], LF_QUEST_GIVE_PC_OFFER);
	lf_quest_add_action(quest, (guint)t_dead, LF_QUEST_OP_GIVE_PC, 0, args, 2, &error);
	g_assert_no_error(error);

	machine = lf_quest_machine_new(LF_QUEST_WORLD(world));
	lf_quest_session_world_attach(world, machine);
	uid = lf_quest_machine_start_quest(machine, quest, &error);
	g_assert_no_error(error);
	if (ids == NULL || n_ids == 0) {
		g_test_skip("the session fixture has no enemies");
		lf_quest_session_world_attach(world, NULL);
		g_clear_object(&machine);
		g_clear_object(&world);
		g_clear_object(&session);
		lf_ts_world_teardown(&ts);
		return;
	}
	g_assert_nonnull(lf_quest_machine_get_binding(machine, uid, "beast")->name);
	ticks(machine, 1);

	/* find the spawned enemy and kill it */
	foe_uid = 0;
	for (i = 0; i < lf_entity_manager_get_count(lf_session_get_entities(session)); i++) {
		LfEntity *entity;
		guint which;

		entity = lf_entity_manager_get_entity(lf_session_get_entities(session), i);
		if (lf_quest_session_world_find_foe(world, lf_entity_get_load_id(entity), &foe_uid, &which)) {
			g_assert_cmpuint(which, ==, foe);
			gold = lf_entity_get_gold(player);
			lf_entity_die(entity, NULL);
			break;
		}
	}
	g_assert_cmpuint(foe_uid, ==, uid);
	g_assert_cmpint(lf_quest_machine_get_foe_kills(machine, uid, "beast"), ==, 1);
	ticks(machine, 2);
	g_assert_true(lf_quest_machine_is_task_set(machine, uid, "dead"));
	g_assert_cmpint(lf_entity_get_gold(player), ==, gold + 25);

	/* the player's casts reach the machine through the M5 hooks */
	{
		g_autoptr(LfQuest) cast = NULL;
		g_autoptr(LfHookEvent) event = NULL;
		guint64 cast_uid;
		gint t_cast;

		cast = lf_quest_new("TCAST", LF_QUEST_SOURCE_BUILDER);
		t_cast = lf_quest_add_task(cast, "startup", LF_QUEST_TASK_HEADLESS, -1, &error);
		lf_quest_add_task(cast, "cast", LF_QUEST_TASK_VARIABLE, -1, &error);
		lf_quest_add_task(cast, "effect", LF_QUEST_TASK_VARIABLE, -1, &error);
		lf_quest_arg_int(&args[0], 42);
		lf_quest_arg_task(&args[1], 1, 0);
		lf_quest_arg_none(&args[2]);
		lf_quest_add_action(cast, (guint)t_cast, LF_QUEST_OP_CAST_SPELL_DO, 0, args, 3, &error);
		lf_quest_arg_string(&args[0], "Heal-Health");
		lf_quest_arg_task(&args[1], 2, 0);
		lf_quest_add_action(cast, (guint)t_cast, LF_QUEST_OP_CAST_EFFECT_DO, 0, args, 2, &error);
		g_assert_no_error(error);
		cast_uid = lf_quest_machine_start_quest(machine, cast, &error);
		g_assert_no_error(error);
		ticks(machine, 1);

		event = lf_hook_event_new(LF_HOOK_SPELL_CAST);
		lf_hook_event_set_int(event, "caster-load-id", 7);
		lf_hook_event_set_int(event, "standard-spell", 42);
		lf_hook_bus_emit(lf_session_get_hooks(session), event);
		ticks(machine, 1);
		g_assert_false(lf_quest_machine_is_task_set(machine, cast_uid, "cast"));
		g_clear_object(&event);
		event = lf_hook_event_new(LF_HOOK_SPELL_CAST);
		lf_hook_event_set_int(event, "caster-load-id", (gint64)LF_ENTITY_PLAYER_LOAD_ID);
		lf_hook_event_set_int(event, "standard-spell", 42);
		lf_hook_bus_emit(lf_session_get_hooks(session), event);
		g_clear_object(&event);
		event = lf_hook_event_new(LF_HOOK_EFFECT_STARTED);
		lf_hook_event_set_int(event, "caster-load-id", (gint64)LF_ENTITY_PLAYER_LOAD_ID);
		lf_hook_event_set_string(event, "key", "Heal-Health");
		lf_hook_bus_emit(lf_session_get_hooks(session), event);
		ticks(machine, 1);
		g_assert_true(lf_quest_machine_is_task_set(machine, cast_uid, "cast"));
		g_assert_true(lf_quest_machine_is_task_set(machine, cast_uid, "effect"));
	}

	lf_quest_session_world_attach(world, NULL);
	g_clear_object(&machine);
	g_clear_object(&world);
	g_clear_object(&session);
	lf_ts_world_teardown(&ts);
}

int
main(
	int    argc,
	char **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/quest/op-table", test_op_table);
	g_test_add_func("/quest/symbols", test_symbols);
	g_test_add_func("/quest/ir/builder", test_ir_builder);
	g_test_add_func("/quest/qbn/front-end", test_qbn_front_end);
	g_test_add_func("/quest/qbn/names-without-symbols", test_qbn_names_without_symbols);
	g_test_add_func("/quest/qbn/qrc-lines", test_qrc_lines);
	g_test_add_func("/quest/dfu/tables", test_dfu_tables);
	g_test_add_func("/quest/dfu/parse-main", test_dfu_parse_main);
	g_test_add_func("/quest/dfu/parse-all-actions", test_dfu_parse_all_actions);
	g_test_add_func("/quest/dfu/errors", test_dfu_errors);
	g_test_add_func("/quest/dfu/warnings", test_dfu_warnings);
	g_test_add_func("/quest/machine/main-flow", test_machine_main_flow);
	g_test_add_func("/quest/machine/deadline", test_machine_deadline);
	g_test_add_func("/quest/machine/clock-macro", test_machine_clock_macro);
	g_test_add_func("/quest/machine/when-task", test_machine_when_task);
	g_test_add_func("/quest/machine/rearm", test_machine_rearm);
	g_test_add_func("/quest/machine/clicks", test_machine_clicks);
	g_test_add_func("/quest/machine/gold", test_machine_gold);
	g_test_add_func("/quest/machine/every-handler", test_machine_every_handler);
	g_test_add_func("/quest/machine/conditions", test_machine_conditions);
	g_test_add_func("/quest/machine/save-restore", test_machine_save_restore);
	g_test_add_func("/quest/machine/restore-errors", test_machine_restore_errors);
	g_test_add_func("/quest/machine/start", test_machine_start);
	g_test_add_func("/quest/machine/journal", test_machine_journal);
	g_test_add_func("/quest/machine/globals", test_machine_globals);
	g_test_add_func("/quest/machine/run-quest", test_machine_run_quest);
	g_test_add_func("/quest/library", test_library);
	g_test_add_func("/quest/session-world", test_session_world);

	return g_test_run();
}
