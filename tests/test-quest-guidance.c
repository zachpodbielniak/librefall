/*
 * test-quest-guidance.c - the quest log's model and the world guidance (M8, U8.2)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LfQuestGuidance on invented quests: the objectives read from the quest
 * IR and the run's state (a scripted LfTqmWorld), the log's filters,
 * orders and search, tracking, abandon and reclaim (suspension in the
 * machine), the herald, the tiers and the save state with its
 * refusals; then on a session of the synthetic town and dungeon
 * (tests/fixtures/lf-test-m6.c): the waypoint's steps (travel, exit,
 * enter, the person, the foe, the area), the hooks, places asked about,
 * "repair active quests" and a save round trip.  No real game data.
 */

#include <librefall.h>
#include <string.h>
#include <glib/gstdio.h>

#include "fixtures/lf-test-data.h"
#include "fixtures/lf-test-m3.h"
#include "fixtures/lf-test-m6.h"
#include "fixtures/lf-test-maps.h"
#include "fixtures/lf-test-quest.h"
#include "fixtures/lf-test-session.h"
#include "fixtures/lf-test-world.h"
#include "quest/lf-quest-machine-private.h"
#include "quest/lf-quest-session-world-private.h"

/* ------------------------------------------------------------------ */
/* the scripted world                                                  */
/* ------------------------------------------------------------------ */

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

static guint64
start_named(
	LfQuestMachine *machine,
	const gchar    *name
){
	g_autoptr(GError) error = NULL;
	guint64 uid;

	uid = lf_quest_machine_start_quest_by_name(machine, name, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(uid, >, 0);
	return uid;
}

static const LfQuestObjective *
find_objective(
	GPtrArray            *objectives,
	LfQuestObjectiveKind  kind
){
	guint i;

	for (i = 0; i < objectives->len; i++) {
		const LfQuestObjective *o;

		o = (const LfQuestObjective *)g_ptr_array_index(objectives, i);
		if (o->kind == kind)
			return o;
	}
	return NULL;
}

/* an invented quest with a journal and a clicked item, no display name */
static const gchar *quest_errand =
	"Quest: TQERRAND\n"
	"QRC:\n"
	"\n"
	"QuestLogEntry:  [1010]\n"
	"%qdt: Fetch the silver comb from the old well before the frost.\n"
	"\n"
	"Message:  1011\n"
	"Here it is.\n"
	"\n"
	"QBN:\n"
	"Item _comb_ trinket\n"
	"Place _well_ remote tavern\n"
	"\n"
	"--\tQuest start-up:\n"
	"\tlog 1010 step 0\n"
	"\tplace item _comb_ at _well_\n"
	"\n"
	"_found_ task:\n"
	"\tclicked item _comb_ saying 1011\n"
	"\tend quest\n";

/* the errand with a second condition on the comb that only speaks
 * (O0A0AL00's "injured foe ... say"): no objective of its own */
static const gchar *quest_chatter =
	"Quest: TQCHATTR\n"
	"QRC:\n"
	"\n"
	"QuestLogEntry:  [1010]\n"
	"%qdt: Fetch the silver comb from the old well before the frost.\n"
	"\n"
	"Message:  1011\n"
	"Here it is.\n"
	"\n"
	"QBN:\n"
	"Item _comb_ trinket\n"
	"Place _well_ remote tavern\n"
	"Foe _rat_ is 1 Rat\n"
	"\n"
	"--\tQuest start-up:\n"
	"\tlog 1010 step 0\n"
	"\tplace item _comb_ at _well_\n"
	"\tplace foe _rat_ at _well_\n"
	"\n"
	"_chat_ task:\n"
	"\tinjured _rat_\n"
	"\tsay 1011\n"
	"\n"
	"_found_ task:\n"
	"\tclicked item _comb_ saying 1011\n"
	"\tend quest\n";

/* a story quest by name (the main quest's prefix) */
static const gchar *quest_story =
	"Quest: S0000123\n"
	"QRC:\n"
	"QuestLogEntry:  [1010]\n"
	"A chapter of the story.\n"
	"\n"
	"QBN:\n"
	"Place _court_ remote tavern\n"
	"\n"
	"--\tQuest start-up:\n"
	"\tlog 1010 step 0\n"
	"\tpc at _court_ set _arrived_\n"
	"\n"
	"variable _arrived_\n";

static guint64
start_text(
	LfQuestMachine *machine,
	const gchar    *text
){
	g_autoptr(LfQuest) quest = NULL;
	g_autoptr(GError) error = NULL;
	guint64 uid;

	quest = lf_tqm_parse(text);
	uid = lf_quest_machine_start_quest(machine, quest, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(uid, >, 0);
	return uid;
}

/* --- objectives --- */

static void
test_objectives_collect(void)
{
	g_autoptr(LfTqmWorld) world = NULL;
	g_autoptr(LfQuestMachine) machine = NULL;
	g_autoptr(GPtrArray) objectives = NULL;
	const LfQuestObjective *o;
	LfQuest *quest;
	guint64 uid;
	gint rats;

	world = lf_tqm_world_new();
	machine = new_machine(world);
	uid = start_named(machine, "TQMAIN");
	ticks(machine, 2);
	quest = lf_quest_machine_get_quest(machine, uid);

	objectives = lf_quest_objectives_collect(machine, uid);
	/* pc at the inn, kill the rats, bring the lantern; the clock is no objective */
	g_assert_cmpuint(objectives->len, ==, 3);
	o = find_objective(objectives, LF_QUEST_OBJECTIVE_GO_TO);
	g_assert_nonnull(o);
	g_assert_cmpstr(o->resource, ==, "inn");
	g_assert_cmpstr(o->task, ==, "arrived");
	g_assert_cmpint(o->site.site_kind, ==, LF_QUEST_SITE_BUILDING);
	g_assert_cmpstr(o->target_name, ==, "Site-inn");
	g_assert_cmpstr(o->text, ==, "Go to Site-inn in Testburg");
	o = find_objective(objectives, LF_QUEST_OBJECTIVE_DEFEAT);
	g_assert_nonnull(o);
	g_assert_cmpstr(o->resource, ==, "rats");
	g_assert_cmpint(o->count, ==, 0);
	g_assert_cmpint(o->total, ==, 2);
	/* the rats were placed at the inn: their site is the inn's */
	g_assert_cmpstr(o->site.name, ==, "Site-inn");
	g_assert_cmpstr(o->text, ==, "Defeat Beast-rats at Site-inn in Testburg");
	o = find_objective(objectives, LF_QUEST_OBJECTIVE_DELIVER);
	g_assert_nonnull(o);
	g_assert_cmpstr(o->resource, ==, "giver");
	g_assert_cmpstr(o->item, ==, "Thing-lantern");
	/* "get item" put the lantern in the inventory; the giver stands nowhere known */
	g_assert_true(o->carried);
	g_assert_cmpint(o->site.site_kind, ==, LF_QUEST_SITE_NONE);
	g_assert_cmpstr(o->text, ==, "Bring Thing-lantern to Npc-giver");
	g_clear_pointer(&objectives, g_ptr_array_unref);

	/* a kill shows as progress */
	rats = lf_quest_find_resource(quest, "rats");
	lf_quest_machine_foe_killed(machine, uid, (guint)rats);
	ticks(machine, 1);
	objectives = lf_quest_objectives_collect(machine, uid);
	o = find_objective(objectives, LF_QUEST_OBJECTIVE_DEFEAT);
	g_assert_nonnull(o);
	g_assert_cmpint(o->count, ==, 1);
	g_clear_pointer(&objectives, g_ptr_array_unref);

	/* reaching the inn sets the task: that objective is done */
	lf_tqm_world_go_to_place(world, (guint)lf_quest_find_resource(quest, "inn"));
	ticks(machine, 3);
	g_assert_true(lf_quest_machine_is_task_set(machine, uid, "arrived"));
	objectives = lf_quest_objectives_collect(machine, uid);
	g_assert_null(find_objective(objectives, LF_QUEST_OBJECTIVE_GO_TO));
	g_assert_nonnull(find_objective(objectives, LF_QUEST_OBJECTIVE_DEFEAT));
	g_clear_pointer(&objectives, g_ptr_array_unref);

	/* a run that is not active has none */
	objectives = lf_quest_objectives_collect(machine, 9999);
	g_assert_cmpuint(objectives->len, ==, 0);
}

static void
test_objectives_item(void)
{
	g_autoptr(LfTqmWorld) world = NULL;
	g_autoptr(LfQuestMachine) machine = NULL;
	g_autoptr(GPtrArray) objectives = NULL;
	const LfQuestObjective *o;
	guint64 uid;
	gint comb;

	world = lf_tqm_world_new();
	machine = new_machine(world);
	uid = start_text(machine, quest_errand);
	ticks(machine, 2);
	objectives = lf_quest_objectives_collect(machine, uid);
	g_assert_cmpuint(objectives->len, ==, 1);
	o = (const LfQuestObjective *)g_ptr_array_index(objectives, 0);
	g_assert_cmpint(o->kind, ==, LF_QUEST_OBJECTIVE_FIND_ITEM);
	g_assert_cmpstr(o->text, ==, "Find Thing-comb at Site-well in Testburg");
	g_clear_pointer(&objectives, g_ptr_array_unref);

	/* carried already: the clicked item is done */
	comb = lf_quest_find_resource(lf_quest_machine_get_quest(machine, uid), "comb");
	lf_tqm_world_set_held(world, uid, (guint)comb, TRUE);
	objectives = lf_quest_objectives_collect(machine, uid);
	g_assert_cmpuint(objectives->len, ==, 0);
}

/* an invented courier: two letters of one name, each delivered to the
 * same person (S0000002's two parchments, Helseth gives one) */
static const gchar *quest_courier =
	"Quest: TQCOURIR\n"
	"QRC:\n"
	"\n"
	"QuestLogEntry:  [1010]\n"
	"%qdt: Carry the letter to the innkeeper.\n"
	"\n"
	"QBN:\n"
	"Item _plain_ letter\n"
	"Item _sealed_ letter\n"
	"Person _p_ group Innkeeper\n"
	"\n"
	"--\tQuest start-up:\n"
	"\tlog 1010 step 0\n"
	"\n"
	"_given_ task:\n"
	"\ttoting _sealed_ and _p_ clicked\n"
	"\ttoting _plain_ and _p_ clicked\n"
	"\tend quest\n";

/* the delivery listed once is carried when the second letter is */
static void
test_objectives_two_items(void)
{
	g_autoptr(LfTqmWorld) world = NULL;
	g_autoptr(LfQuestMachine) machine = NULL;
	g_autoptr(GPtrArray) objectives = NULL;
	const LfQuestObjective *o;
	guint64 uid;
	gint plain;

	world = lf_tqm_world_new();
	lf_tqm_world_name(world, "plain", "Letter");
	lf_tqm_world_name(world, "sealed", "Letter");
	machine = new_machine(world);
	uid = start_text(machine, quest_courier);
	ticks(machine, 2);
	objectives = lf_quest_objectives_collect(machine, uid);
	g_assert_cmpuint(objectives->len, ==, 1);
	o = (const LfQuestObjective *)g_ptr_array_index(objectives, 0);
	g_assert_cmpint(o->kind, ==, LF_QUEST_OBJECTIVE_DELIVER);
	g_assert_false(o->carried);
	g_clear_pointer(&objectives, g_ptr_array_unref);

	/* the second letter (the one listed last) in the pack */
	plain = lf_quest_find_resource(lf_quest_machine_get_quest(machine, uid), "plain");
	lf_tqm_world_set_held(world, uid, (guint)plain, TRUE);
	objectives = lf_quest_objectives_collect(machine, uid);
	g_assert_cmpuint(objectives->len, ==, 1);
	g_assert_true(((const LfQuestObjective *)g_ptr_array_index(objectives, 0))->carried);
}

/* the courier delivered: the innkeeper muted (a muted person ignores
 * clicks), and a foe's wound that only speaks (S0000002's battlemage) */
static const gchar *quest_courier_done =
	"Quest: TQCOURDN\n"
	"QRC:\n"
	"\n"
	"QuestLogEntry:  [1010]\n"
	"%qdt: Carry the letter to the innkeeper.\n"
	"\n"
	"Message:  1011\n"
	"Ouch.\n"
	"\n"
	"QBN:\n"
	"Item _plain_ letter\n"
	"Person _p_ group Innkeeper\n"
	"Foe _mage_ is 1 Rat\n"
	"\n"
	"--\tQuest start-up:\n"
	"\tlog 1010 step 0\n"
	"\tmute npc _p_\n"
	"\n"
	"_given_ task:\n"
	"\ttoting _plain_ and _p_ clicked\n"
	"\tend quest\n"
	"\n"
	"_hurt_ task:\n"
	"\tinjured _mage_ saying 1011\n";

/* nothing to do: the muted person's delivery and the speaking wound */
static void
test_objectives_muted(void)
{
	g_autoptr(LfTqmWorld) world = NULL;
	g_autoptr(LfQuestMachine) machine = NULL;
	g_autoptr(GPtrArray) objectives = NULL;
	guint64 uid;

	world = lf_tqm_world_new();
	machine = new_machine(world);
	uid = start_text(machine, quest_courier_done);
	ticks(machine, 2);
	objectives = lf_quest_objectives_collect(machine, uid);
	g_assert_cmpuint(objectives->len, ==, 0);
}

/* a letter for a story individual never placed: their court */
static const gchar *quest_court_letter =
	"Quest: TQCOURLT\n"
	"QRC:\n"
	"\n"
	"QuestLogEntry:  [1010]\n"
	"%qdt: Take the letter back to the knight.\n"
	"\n"
	"QBN:\n"
	"Item _plain_ letter\n"
	"Person _knight_ named Sir_Testalot male\n"
	"\n"
	"--\tQuest start-up:\n"
	"\tlog 1010 step 0\n"
	"\n"
	"_given_ task:\n"
	"\ttoting _plain_ and _knight_ clicked\n"
	"\tend quest\n";

/* the delivery's site is the individual's court (S0000004's parchment
 * back to Princess Morgiah had none) */
static void
test_objectives_court_delivery(void)
{
	g_autoptr(LfTqmWorld) world = NULL;
	g_autoptr(LfQuestMachine) machine = NULL;
	g_autoptr(GPtrArray) objectives = NULL;
	const LfQuestObjective *o;
	guint64 uid;

	world = lf_tqm_world_new();
	machine = new_machine(world);
	uid = start_text(machine, quest_court_letter);
	ticks(machine, 2);
	objectives = lf_quest_objectives_collect(machine, uid);
	g_assert_cmpuint(objectives->len, ==, 1);
	o = (const LfQuestObjective *)g_ptr_array_index(objectives, 0);
	g_assert_cmpint(o->kind, ==, LF_QUEST_OBJECTIVE_DELIVER);
	g_assert_cmpint(o->site.site_kind, ==, LF_QUEST_SITE_DUNGEON);
	g_assert_cmpint(o->site.faction_id, ==, 500);
	g_assert_cmpint(o->site.map_x, ==, 207);
	g_assert_cmpint(o->site.map_y, ==, 213);
}

/* a condition whose task only speaks is no objective */
static void
test_objectives_inert(void)
{
	g_autoptr(LfTqmWorld) world = NULL;
	g_autoptr(LfQuestMachine) machine = NULL;
	g_autoptr(GPtrArray) objectives = NULL;
	guint64 uid;

	world = lf_tqm_world_new();
	machine = new_machine(world);
	uid = start_text(machine, quest_chatter);
	ticks(machine, 2);
	objectives = lf_quest_objectives_collect(machine, uid);
	g_assert_cmpuint(objectives->len, ==, 1);
	g_assert_cmpint(((const LfQuestObjective *)g_ptr_array_index(objectives, 0))->kind, ==,
	                LF_QUEST_OBJECTIVE_FIND_ITEM);
}

/* an invented quest asking for an individual at court and a level (M8 U8.9) */
static const gchar *quest_court =
	"Quest: TQCOURT\n"
	"QRC:\n"
	"QuestLogEntry:  [1010]\n"
	"%qdt: Seek out the royal families.\n"
	"\n"
	"QBN:\n"
	"--\tQuest start-up:\n"
	"\tlog 1010 step 0\n"
	"\n"
	"_met_ task:\n"
	"\twhen Sir_Testalot is available\n"
	"\n"
	"_grown_ task:\n"
	"\tlevel 9 completed\n";

/* "when NPC is available" is a court objective, "level N completed" the player's level */
static void
test_objectives_court(void)
{
	g_autoptr(LfTqmWorld) world = NULL;
	g_autoptr(LfQuestMachine) machine = NULL;
	g_autoptr(GPtrArray) objectives = NULL;
	const LfQuestObjective *o;
	guint64 uid;

	world = lf_tqm_world_new();
	machine = new_machine(world);
	uid = start_text(machine, quest_court);
	ticks(machine, 2);
	objectives = lf_quest_objectives_collect(machine, uid);
	g_assert_cmpuint(objectives->len, ==, 2);

	/* the invented individual is faction 500: Cyndassa's court at Daggerfall */
	o = find_objective(objectives, LF_QUEST_OBJECTIVE_TALK_TO);
	g_assert_nonnull(o);
	g_assert_null(o->resource);
	g_assert_cmpstr(o->task, ==, "met");
	g_assert_cmpint(o->site.site_kind, ==, LF_QUEST_SITE_DUNGEON);
	g_assert_cmpint(o->site.faction_id, ==, 500);
	g_assert_cmpint(o->site.map_x, ==, 207);
	g_assert_cmpint(o->site.map_y, ==, 213);

	o = find_objective(objectives, LF_QUEST_OBJECTIVE_CLEAR_LEVEL);
	g_assert_nonnull(o);
	g_assert_cmpint(o->total, ==, 9);
	g_assert_cmpint(o->count, ==, 5);
	g_assert_cmpstr(o->text, ==, "Reach level 9");
}

/* the opening's letter, invented: Lady Brisienna's run with its task S.03 */
static const gchar *quest_letter =
	"Quest: _BRISIEN\n"
	"QRC:\n"
	"QuestLogEntry:  [1010]\n"
	"A letter to deliver.\n"
	"\n"
	"QBN:\n"
	"--\tQuest start-up:\n"
	"\tlog 1010 step 0\n"
	"\n"
	"variable _S.03_\n";

/* the court objective waits until the letter is handed over (S.03 set or the run ended) */
static void
test_objectives_court_gate(void)
{
	g_autoptr(LfTqmWorld) world = NULL;
	g_autoptr(LfQuestMachine) machine = NULL;
	g_autoptr(GPtrArray) objectives = NULL;
	guint64 letter;
	guint64 uid;

	world = lf_tqm_world_new();
	machine = new_machine(world);
	letter = start_text(machine, quest_letter);
	uid = start_text(machine, quest_court);
	ticks(machine, 2);
	g_assert_cmpuint(lf_quest_machine_find_quest(machine, "_BRISIEN"), ==, letter);

	/* the letter not handed over: no court yet, the level still shows */
	objectives = lf_quest_objectives_collect(machine, uid);
	g_assert_null(find_objective(objectives, LF_QUEST_OBJECTIVE_TALK_TO));
	g_assert_nonnull(find_objective(objectives, LF_QUEST_OBJECTIVE_CLEAR_LEVEL));
	g_clear_pointer(&objectives, g_ptr_array_unref);

	/* S.03 set: the royals are the next thing to do */
	g_assert_true(lf_quest_machine_set_task(machine, letter, "S.03", TRUE));
	objectives = lf_quest_objectives_collect(machine, uid);
	g_assert_nonnull(find_objective(objectives, LF_QUEST_OBJECTIVE_TALK_TO));
	g_clear_pointer(&objectives, g_ptr_array_unref);

	/* S.03 cleared again but the run ended: still shown */
	g_assert_true(lf_quest_machine_set_task(machine, letter, "S.03", FALSE));
	objectives = lf_quest_objectives_collect(machine, uid);
	g_assert_null(find_objective(objectives, LF_QUEST_OBJECTIVE_TALK_TO));
	g_clear_pointer(&objectives, g_ptr_array_unref);
	lf_quest_machine_end_quest(machine, letter);
	/* Quest.EndQuest: complete two ticks later */
	ticks(machine, 3);
	objectives = lf_quest_objectives_collect(machine, uid);
	g_assert_nonnull(find_objective(objectives, LF_QUEST_OBJECTIVE_TALK_TO));
}

/* a "pc at" whose task the quest clears again stays done for the guidance */
static void
test_objectives_reached(void)
{
	g_autoptr(LfTqmWorld) world = NULL;
	g_autoptr(LfQuestMachine) machine = NULL;
	g_autoptr(LfQuestGuidance) guidance = NULL;
	g_autoptr(GPtrArray) raw = NULL;
	g_autoptr(GPtrArray) guided = NULL;
	guint64 uid;

	world = lf_tqm_world_new();
	machine = new_machine(world);
	guidance = lf_quest_guidance_new(machine, NULL);
	uid = start_named(machine, "TQMAIN");
	ticks(machine, 2);
	lf_tqm_world_go_to_place(world, (guint)lf_quest_find_resource(lf_quest_machine_get_quest(machine, uid), "inn"));
	ticks(machine, 3);
	g_assert_true(lf_quest_machine_is_task_set(machine, uid, "arrived"));
	/* the quest (or the player leaving) clears the task again */
	g_assert_true(lf_quest_machine_set_task(machine, uid, "arrived", FALSE));
	lf_tqm_world_go_nowhere(world);
	raw = lf_quest_objectives_collect(machine, uid);
	g_assert_nonnull(find_objective(raw, LF_QUEST_OBJECTIVE_GO_TO));
	guided = lf_quest_guidance_get_objectives(guidance, uid);
	g_assert_null(find_objective(guided, LF_QUEST_OBJECTIVE_GO_TO));
	g_assert_nonnull(find_objective(guided, LF_QUEST_OBJECTIVE_DEFEAT));
}

/* --- the log --- */

static void
test_log_filters(void)
{
	g_autoptr(LfTqmWorld) world = NULL;
	g_autoptr(LfQuestMachine) machine = NULL;
	g_autoptr(LfQuestGuidance) guidance = NULL;
	g_autoptr(GPtrArray) rows = NULL;
	const LfQuestLogItem *row;
	guint64 lantern;
	guint64 errand;

	world = lf_tqm_world_new();
	machine = new_machine(world);
	guidance = lf_quest_guidance_new(machine, NULL);
	lantern = start_named(machine, "TQMAIN");
	errand = start_text(machine, quest_errand);
	ticks(machine, 2);

	/* both are in the log; by name: the comb's journal title before "The Lantern" */
	rows = lf_quest_guidance_list(guidance, LF_QUEST_LOG_FILTER_ALL, LF_QUEST_LOG_SORT_NAME, NULL);
	g_assert_cmpuint(rows->len, ==, 2);
	row = (const LfQuestLogItem *)g_ptr_array_index(rows, 0);
	g_assert_cmpuint(row->uid, ==, errand);
	/* no display name: the journal's first words, after its date */
	g_assert_cmpstr(row->title, ==, "Fetch the silver comb from the old well...");
	g_assert_cmpstr(row->zone, ==, "Testshire");
	g_assert_cmpint(row->deadline, ==, -1);
	g_assert_nonnull(row->journal);
	row = (const LfQuestLogItem *)g_ptr_array_index(rows, 1);
	g_assert_cmpuint(row->uid, ==, lantern);
	g_assert_cmpstr(row->title, ==, "The Lantern Errand");
	g_assert_cmpint(row->deadline, >, 0);
	g_assert_cmpuint(row->objectives->len, ==, 3);
	g_clear_pointer(&rows, g_ptr_array_unref);

	/* the deadline sort puts the timed quest first */
	rows = lf_quest_guidance_list(guidance, LF_QUEST_LOG_FILTER_ALL, LF_QUEST_LOG_SORT_DEADLINE, NULL);
	g_assert_cmpuint(((const LfQuestLogItem *)g_ptr_array_index(rows, 0))->uid, ==, lantern);
	g_clear_pointer(&rows, g_ptr_array_unref);
	rows = lf_quest_guidance_list(guidance, LF_QUEST_LOG_FILTER_ALL, LF_QUEST_LOG_SORT_STARTED, NULL);
	g_assert_cmpuint(((const LfQuestLogItem *)g_ptr_array_index(rows, 0))->uid, ==, lantern);
	g_clear_pointer(&rows, g_ptr_array_unref);

	/* search: every word, any case, in titles, journals and objectives */
	rows = lf_quest_guidance_list(guidance, LF_QUEST_LOG_FILTER_ALL, LF_QUEST_LOG_SORT_NAME, "LANTERN");
	g_assert_cmpuint(rows->len, ==, 1);
	g_clear_pointer(&rows, g_ptr_array_unref);
	rows = lf_quest_guidance_list(guidance, LF_QUEST_LOG_FILTER_ALL, LF_QUEST_LOG_SORT_NAME,
	                              "silver well");
	g_assert_cmpuint(rows->len, ==, 1);
	g_assert_cmpuint(((const LfQuestLogItem *)g_ptr_array_index(rows, 0))->uid, ==, errand);
	g_clear_pointer(&rows, g_ptr_array_unref);
	rows = lf_quest_guidance_list(guidance, LF_QUEST_LOG_FILTER_ALL, LF_QUEST_LOG_SORT_NAME, "beast-rats");
	g_assert_cmpuint(rows->len, ==, 1);
	g_clear_pointer(&rows, g_ptr_array_unref);
	rows = lf_quest_guidance_list(guidance, LF_QUEST_LOG_FILTER_ALL, LF_QUEST_LOG_SORT_NAME,
	                              "silver nothing");
	g_assert_cmpuint(rows->len, ==, 0);
	g_clear_pointer(&rows, g_ptr_array_unref);

	/* the tracked filter: auto-track (the default) tracked both */
	rows = lf_quest_guidance_list(guidance, LF_QUEST_LOG_FILTER_TRACKED, LF_QUEST_LOG_SORT_NAME, NULL);
	g_assert_cmpuint(rows->len, ==, 2);
	g_clear_pointer(&rows, g_ptr_array_unref);
	g_assert_true(lf_quest_guidance_set_tracked(guidance, errand, FALSE));
	rows = lf_quest_guidance_list(guidance, LF_QUEST_LOG_FILTER_TRACKED, LF_QUEST_LOG_SORT_NAME, NULL);
	g_assert_cmpuint(rows->len, ==, 1);
	g_clear_pointer(&rows, g_ptr_array_unref);

	/* an ended quest leaves the log and the tracker */
	lf_quest_machine_end_quest(machine, lantern);
	ticks(machine, 3);
	rows = lf_quest_guidance_list(guidance, LF_QUEST_LOG_FILTER_ALL, LF_QUEST_LOG_SORT_NAME, NULL);
	g_assert_cmpuint(rows->len, ==, 1);
	g_assert_false(lf_quest_guidance_is_tracked(guidance, lantern));
	g_assert_null(lf_quest_guidance_get_log_item(guidance, lantern));
}

/* --- tracking --- */

static void
count_changed(guint *changed)
{
	(*changed)++;
}

static void
test_tracking(void)
{
	g_autoptr(LfTqmWorld) world = NULL;
	g_autoptr(LfQuestMachine) machine = NULL;
	g_autoptr(LfQuestGuidance) guidance = NULL;
	g_autoptr(LfConfig) config = NULL;
	g_autofree guint64 *tracked = NULL;
	guint64 lantern;
	guint64 errand;
	guint n;

	world = lf_tqm_world_new();
	machine = new_machine(world);
	config = lf_config_new();
	g_object_set(config, "quests-max-tracked", 1, NULL);
	guidance = lf_quest_guidance_new(machine, config);
	lantern = start_named(machine, "TQMAIN");
	errand = start_text(machine, quest_errand);
	ticks(machine, 2);

	/* the limit: the first quest is tracked, the second finds no room */
	g_assert_true(lf_quest_guidance_is_tracked(guidance, lantern));
	g_assert_false(lf_quest_guidance_is_tracked(guidance, errand));
	g_assert_false(lf_quest_guidance_set_tracked(guidance, errand, TRUE));
	g_assert_cmpuint(lf_quest_guidance_get_focus(guidance), ==, lantern);

	/* the focus takes the place of the last tracked one */
	g_assert_true(lf_quest_guidance_set_focus(guidance, errand));
	tracked = lf_quest_guidance_get_tracked(guidance, &n);
	g_assert_cmpuint(n, ==, 1);
	g_assert_cmpuint(tracked[0], ==, errand);
	g_clear_pointer(&tracked, g_free);

	/* a bigger limit, the focus moves to the front */
	g_object_set(config, "quests-max-tracked", 3, NULL);
	g_assert_true(lf_quest_guidance_set_tracked(guidance, lantern, TRUE));
	g_assert_true(lf_quest_guidance_set_focus(guidance, lantern));

	/* asking for the focus it already has (a script every tick) is a
	 * no-op: no "changed", so the planned path is not thrown away */
	{
		guint changed = 0;
		gulong id;

		id = g_signal_connect_swapped(guidance, "changed", G_CALLBACK(count_changed), &changed);
		g_assert_true(lf_quest_guidance_set_focus(guidance, lantern));
		g_assert_true(lf_quest_guidance_set_focus(guidance, lantern));
		g_assert_cmpuint(changed, ==, 0);
		g_assert_true(lf_quest_guidance_set_focus(guidance, errand));
		g_assert_cmpuint(changed, >=, 1);
		changed = 0;
		g_assert_true(lf_quest_guidance_set_focus(guidance, lantern));
		g_assert_cmpuint(changed, >=, 1);
		g_signal_handler_disconnect(guidance, id);
	}
	tracked = lf_quest_guidance_get_tracked(guidance, &n);
	g_assert_cmpuint(n, ==, 2);
	g_assert_cmpuint(tracked[0], ==, lantern);
	g_assert_cmpuint(tracked[1], ==, errand);

	/* a run that is not in the log cannot be tracked */
	g_assert_false(lf_quest_guidance_set_tracked(guidance, 777, TRUE));
}

/* --- abandon and reclaim --- */

static void
test_abandon_reclaim(void)
{
	g_autoptr(LfTqmWorld) world = NULL;
	g_autoptr(LfQuestMachine) machine = NULL;
	g_autoptr(LfQuestGuidance) guidance = NULL;
	g_autoptr(GPtrArray) rows = NULL;
	g_autoptr(GPtrArray) objectives = NULL;
	g_autoptr(GError) error = NULL;
	guint64 lantern;
	guint64 story;
	gint rats;

	world = lf_tqm_world_new();
	machine = new_machine(world);
	guidance = lf_quest_guidance_new(machine, NULL);
	lantern = start_named(machine, "TQMAIN");
	story = start_text(machine, quest_story);
	ticks(machine, 2);
	rats = lf_quest_find_resource(lf_quest_machine_get_quest(machine, lantern), "rats");

	g_assert_true(lf_quest_guidance_abandon(guidance, lantern, &error));
	g_assert_no_error(error);
	g_assert_true(lf_quest_guidance_is_abandoned(guidance, lantern));
	g_assert_true(lf_quest_machine_is_suspended(machine, lantern));
	g_assert_false(lf_quest_guidance_is_tracked(guidance, lantern));
	rows = lf_quest_guidance_list(guidance, LF_QUEST_LOG_FILTER_ACTIVE, LF_QUEST_LOG_SORT_NAME, NULL);
	g_assert_cmpuint(rows->len, ==, 1);
	g_clear_pointer(&rows, g_ptr_array_unref);
	rows = lf_quest_guidance_list(guidance, LF_QUEST_LOG_FILTER_ABANDONED, LF_QUEST_LOG_SORT_NAME, NULL);
	g_assert_cmpuint(rows->len, ==, 1);
	g_assert_true(((const LfQuestLogItem *)g_ptr_array_index(rows, 0))->abandoned);
	g_clear_pointer(&rows, g_ptr_array_unref);
	/* an abandoned quest has no waypoint step and cannot be tracked */
	g_assert_false(lf_quest_guidance_set_tracked(guidance, lantern, TRUE));

	/* nothing of it runs: kills are not taken, reaching the inn sets nothing */
	lf_quest_machine_foe_killed(machine, lantern, (guint)rats);
	lf_tqm_world_go_to_place(world, (guint)lf_quest_find_resource(lf_quest_machine_get_quest(machine, lantern), "inn"));
	ticks(machine, 3);
	g_assert_cmpint(lf_quest_machine_get_foe_kills(machine, lantern, "rats"), ==, 0);
	g_assert_false(lf_quest_machine_is_task_set(machine, lantern, "arrived"));
	g_assert_false(lf_quest_machine_click(machine, lantern,
	                                      (guint)lf_quest_find_resource(lf_quest_machine_get_quest(machine, lantern), "giver")));

	/* abandoning twice, an unknown run, a story quest: refused */
	g_assert_false(lf_quest_guidance_abandon(guidance, lantern, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_false(lf_quest_guidance_abandon(guidance, 4242, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	g_assert_false(lf_quest_guidance_abandon(guidance, story, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_false(lf_quest_guidance_reclaim(guidance, story, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);

	/* reclaimed: it runs again from where it was, and is tracked */
	g_assert_true(lf_quest_guidance_reclaim(guidance, lantern, &error));
	g_assert_no_error(error);
	g_assert_false(lf_quest_machine_is_suspended(machine, lantern));
	g_assert_true(lf_quest_guidance_is_tracked(guidance, lantern));
	ticks(machine, 3);
	g_assert_true(lf_quest_machine_is_task_set(machine, lantern, "arrived"));
	objectives = lf_quest_objectives_collect(machine, lantern);
	g_assert_null(find_objective(objectives, LF_QUEST_OBJECTIVE_GO_TO));
}

/* --- the herald --- */

typedef struct {
	GPtrArray *texts;
	GArray    *kinds;
} Heard;

static void
on_herald(
	LfQuestGuidance   *guidance,
	guint64            uid,
	LfQuestHeraldKind  kind,
	const gchar       *text,
	gpointer           user_data
){
	Heard *heard;
	gint value;

	(void)guidance;
	(void)uid;
	heard = (Heard *)user_data;
	value = (gint)kind;
	g_array_append_val(heard->kinds, value);
	g_ptr_array_add(heard->texts, g_strdup(text));
}

static guint
heard_count(
	Heard             *heard,
	LfQuestHeraldKind  kind
){
	guint n;
	guint i;

	n = 0;
	for (i = 0; i < heard->kinds->len; i++) {
		if (g_array_index(heard->kinds, gint, i) == (gint)kind)
			n++;
	}
	return n;
}

static void
test_herald(void)
{
	g_autoptr(LfTqmWorld) world = NULL;
	g_autoptr(LfQuestMachine) machine = NULL;
	g_autoptr(LfQuestGuidance) guidance = NULL;
	Heard heard;
	guint64 lantern;
	guint64 errand;

	world = lf_tqm_world_new();
	machine = new_machine(world);
	guidance = lf_quest_guidance_new(machine, NULL);
	heard.texts = g_ptr_array_new_with_free_func(g_free);
	heard.kinds = g_array_new(FALSE, FALSE, sizeof(gint));
	g_signal_connect(guidance, "herald", G_CALLBACK(on_herald), &heard);

	lantern = start_named(machine, "TQMAIN");
	errand = start_text(machine, quest_errand);
	ticks(machine, 2);
	/* both entered the log with their first journal step */
	g_assert_cmpuint(heard_count(&heard, LF_QUEST_HERALD_STARTED), ==, 2);
	g_assert_cmpuint(heard_count(&heard, LF_QUEST_HERALD_JOURNAL_UPDATED), ==, 0);
	g_assert_true(g_ptr_array_find_with_equal_func(heard.texts, "New quest: The Lantern Errand",
	                                               g_str_equal, NULL));

	/* the lantern's one-day clock: the last day, once */
	lf_quest_guidance_update(guidance);
	lf_quest_guidance_update(guidance);
	g_assert_cmpuint(heard_count(&heard, LF_QUEST_HERALD_LAST_DAY), ==, 1);
	g_assert_true(g_ptr_array_find_with_equal_func(heard.texts, "Last day: The Lantern Errand",
	                                               g_str_equal, NULL));

	/* a new step of a quest in the log */
	{
		LfQuestRun *run;

		run = lf_quest_machine_find_run(machine, errand);
		lf_quest_machine_add_log_step(machine, run, 1, 1010);
	}
	g_assert_cmpuint(heard_count(&heard, LF_QUEST_HERALD_JOURNAL_UPDATED), ==, 1);

	/* the end */
	lf_quest_machine_end_quest(machine, lantern);
	ticks(machine, 3);
	g_assert_cmpuint(heard_count(&heard, LF_QUEST_HERALD_DONE) + heard_count(&heard, LF_QUEST_HERALD_FAILED),
	                 ==, 1);
	g_ptr_array_unref(heard.texts);
	g_array_unref(heard.kinds);
}

/* --- tiers --- */

static void
test_tiers(void)
{
	g_autoptr(LfTqmWorld) world = NULL;
	g_autoptr(LfQuestMachine) machine = NULL;
	g_autoptr(LfQuestGuidance) guidance = NULL;
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(LfQuestWaypoint) w = NULL;
	g_autoptr(GPtrArray) marks = NULL;
	guint64 lantern;

	world = lf_tqm_world_new();
	machine = new_machine(world);
	config = lf_config_new();
	guidance = lf_quest_guidance_new(machine, config);
	lantern = start_named(machine, "TQMAIN");
	ticks(machine, 2);

	/* classic by default: the journal only */
	g_assert_cmpint(lf_quest_guidance_get_tier(guidance), ==, LF_QUEST_GUIDANCE_TIER_JOURNAL);
	w = lf_quest_guidance_get_waypoint(guidance, 0);
	g_assert_nonnull(w);
	g_assert_cmpuint(w->uid, ==, lantern);
	g_assert_cmpint(w->step, ==, LF_QUEST_WAYPOINT_STEP_NONE);
	g_assert_false(w->has_position);
	/* the site's map pixel is known (the log shows it), not pointed at */
	g_assert_cmpint(w->map_x, >=, 100);
	g_clear_pointer(&w, lf_quest_waypoint_free);
	marks = lf_quest_guidance_get_map_marks(guidance);
	g_assert_cmpuint(marks->len, ==, 0);
	g_clear_pointer(&marks, g_ptr_array_unref);

	/* the option, then the character's own choice over it */
	g_object_set(config, "quests-guidance", LF_QUEST_GUIDANCE_TIER_TOWN, NULL);
	g_assert_cmpint(lf_quest_guidance_get_tier(guidance), ==, LF_QUEST_GUIDANCE_TIER_TOWN);
	/* the inn and the rats at the inn; the giver has no site */
	marks = lf_quest_guidance_get_map_marks(guidance);
	g_assert_cmpuint(marks->len, ==, 2);
	g_clear_pointer(&marks, g_ptr_array_unref);
	lf_quest_guidance_set_character_tier(guidance, LF_QUEST_GUIDANCE_TIER_EXACT);
	g_assert_cmpint(lf_quest_guidance_get_tier(guidance), ==, LF_QUEST_GUIDANCE_TIER_EXACT);
	g_assert_cmpint(lf_quest_guidance_get_character_tier(guidance), ==, LF_QUEST_GUIDANCE_TIER_EXACT);
	lf_quest_guidance_set_character_tier(guidance, 99);
	g_assert_cmpint(lf_quest_guidance_get_character_tier(guidance), ==, -1);
	g_assert_cmpint(lf_quest_guidance_get_tier(guidance), ==, LF_QUEST_GUIDANCE_TIER_TOWN);

	/* without a session, no positions at any tier */
	w = lf_quest_guidance_get_waypoint(guidance, lantern);
	g_assert_nonnull(w);
	g_assert_false(w->has_position);
}

/* --- the save state --- */

static void
test_save_state(void)
{
	g_autoptr(LfTqmWorld) world = NULL;
	g_autoptr(LfQuestMachine) machine = NULL;
	g_autoptr(LfQuestGuidance) guidance = NULL;
	g_autoptr(LfQuestGuidance) restored = NULL;
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GVariant) bad = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree guint64 *tracked = NULL;
	GVariantDict dict;
	guint64 lantern;
	guint64 errand;
	guint n;

	world = lf_tqm_world_new();
	machine = new_machine(world);
	guidance = lf_quest_guidance_new(machine, NULL);
	lantern = start_named(machine, "TQMAIN");
	errand = start_text(machine, quest_errand);
	ticks(machine, 2);
	g_assert_true(lf_quest_guidance_set_focus(guidance, errand));
	g_assert_true(lf_quest_guidance_abandon(guidance, lantern, NULL));
	g_assert_true(lf_quest_guidance_mark_asked(guidance, errand, 1));
	g_assert_false(lf_quest_guidance_mark_asked(guidance, errand, 1));
	lf_quest_guidance_set_character_tier(guidance, LF_QUEST_GUIDANCE_TIER_TOWN);
	state = g_variant_ref_sink(lf_quest_guidance_save_state(guidance));
	g_assert_cmpstr(g_variant_get_type_string(state), ==, "a{sv}");

	/* a fresh guidance over the same runs (a load); the machine forgot the suspension */
	lf_quest_machine_set_suspended(machine, lantern, FALSE);
	restored = lf_quest_guidance_new(machine, NULL);
	g_assert_true(lf_quest_guidance_restore_state(restored, state, &error));
	g_assert_no_error(error);
	tracked = lf_quest_guidance_get_tracked(restored, &n);
	g_assert_cmpuint(n, ==, 1);
	g_assert_cmpuint(tracked[0], ==, errand);
	g_assert_true(lf_quest_guidance_is_abandoned(restored, lantern));
	g_assert_true(lf_quest_machine_is_suspended(machine, lantern));
	g_assert_true(lf_quest_guidance_is_asked(restored, errand, 1));
	g_assert_cmpint(lf_quest_guidance_get_character_tier(restored), ==, LF_QUEST_GUIDANCE_TIER_TOWN);

	/* refusals leave the state alone */
	bad = g_variant_ref_sink(g_variant_new_int32(1));
	g_assert_false(lf_quest_guidance_restore_state(restored, bad, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_clear_pointer(&bad, g_variant_unref);
	g_variant_dict_init(&dict, state);
	g_variant_dict_insert(&dict, "tier", "i", 7);
	bad = g_variant_ref_sink(g_variant_dict_end(&dict));
	g_assert_false(lf_quest_guidance_restore_state(restored, bad, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_clear_pointer(&bad, g_variant_unref);
	g_variant_dict_init(&dict, state);
	g_variant_dict_insert(&dict, "version", "u", 99);
	bad = g_variant_ref_sink(g_variant_dict_end(&dict));
	g_assert_false(lf_quest_guidance_restore_state(restored, bad, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_clear_pointer(&bad, g_variant_unref);
	g_variant_dict_init(&dict, state);
	g_variant_dict_remove(&dict, "tracked");
	bad = g_variant_ref_sink(g_variant_dict_end(&dict));
	g_assert_false(lf_quest_guidance_restore_state(restored, bad, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_true(lf_quest_guidance_is_abandoned(restored, lantern));
	g_assert_cmpint(lf_quest_guidance_get_character_tier(restored), ==, LF_QUEST_GUIDANCE_TIER_TOWN);

	/* a reset forgets it all */
	lf_quest_guidance_reset(restored);
	g_assert_false(lf_quest_guidance_is_abandoned(restored, lantern));
	g_assert_false(lf_quest_guidance_is_asked(restored, errand, 1));
	g_assert_cmpint(lf_quest_guidance_get_character_tier(restored), ==, -1);
}

/* ------------------------------------------------------------------ */
/* the session fixture (the synthetic town and dungeon)                 */
/* ------------------------------------------------------------------ */

/* the spaces world's town blocks: building 1 has the interior */
#define TAVERN (1)

/* an invented quest in the dungeon of Castle Test: be there, kill two rats */
static const gchar *quest_guide =
	"Quest: TQGUIDE\n"
	"DisplayName: The Rats of the Keep\n"
	"QRC:\n"
	"\n"
	"QuestLogEntry:  [1010]\n"
	"Rats infest _keep_.\n"
	"\n"
	"QBN:\n"
	"Place _keep_ permanent oldkeep\n"
	"\n"
	"Foe _rats_ is 2 Rat\n"
	"\n"
	"--\tQuest start-up:\n"
	"\tlog 1010 step 0\n"
	"\tplace foe _rats_ at _keep_\n"
	"\tpc at _keep_ set _there_\n"
	"\n"
	"variable _there_\n"
	"\n"
	"_cleared_ task:\n"
	"\tkilled 2 _rats_\n"
	"\tend quest\n";

typedef struct {
	LfTsWorld            world;
	gchar               *dfu;
	gchar               *saves;
	LfSession           *session;
	LfQuestMachine      *machine;
	LfQuestSessionWorld *qworld;
	LfQuestGuidance     *guidance;
} Fx;

static void
add_winter_textures(const gchar *arena2)
{
	static const gchar *pairs[][2] = {
		{ "TEXTURE.302", "TEXTURE.303" },
		{ "TEXTURE.504", "TEXTURE.505" },
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS(pairs); i++) {
		g_autofree gchar *from = NULL;
		g_autofree gchar *to = NULL;
		g_autofree gchar *contents = NULL;
		gsize length;

		from = g_build_filename(arena2, pairs[i][0], NULL);
		to = g_build_filename(arena2, pairs[i][1], NULL);
		if (g_file_test(to, G_FILE_TEST_EXISTS))
			continue;
		g_assert_true(g_file_get_contents(from, &contents, &length, NULL));
		g_assert_true(g_file_set_contents(to, contents, (gssize)length, NULL));
	}
}

static LfQuestSiteBuilding *
site(
	guint bx,
	guint by,
	guint record,
	gint  type
){
	LfQuestSiteBuilding *b;
	LfQuestMarker marker;

	b = lf_quest_site_building_new(bx, by, record, type);
	b->quality = 10;
	marker.position[0] = 2.0f;
	marker.position[1] = 0.0f;
	marker.position[2] = -3.0f;
	g_array_append_val(b->spawn_markers, marker);
	marker.position[0] = 4.0f;
	g_array_append_val(b->item_markers, marker);
	return b;
}

/* block 0's building is a tavern, block 1's a guild hall, block 2's a house */
static GPtrArray *
fake_buildings(
	LfQuestSessionWorld *world,
	LfLocation          *location,
	gpointer             user_data
){
	GPtrArray *out;

	(void)world;
	(void)user_data;
	out = g_ptr_array_new_with_free_func((GDestroyNotify)lf_quest_site_building_free);
	if (g_strcmp0(lf_location_get_name(location), LF_TS_TOWN_NAME) != 0)
		return out;
	g_ptr_array_add(out, site(0, 0, TAVERN, LF_BUILDING_TYPE_TAVERN));
	g_ptr_array_add(out, site(1, 0, TAVERN, LF_BUILDING_TYPE_GUILD_HALL));
	g_ptr_array_add(out, site(2, 0, TAVERN, LF_BUILDING_TYPE_HOUSE1));
	return out;
}

static gboolean
fake_dungeon(
	LfQuestSessionWorld *world,
	LfLocation          *location,
	GArray              *spawn,
	GArray              *item,
	gpointer             user_data
){
	LfQuestMarker marker;

	(void)world;
	(void)user_data;
	if (!lf_location_has_dungeon(location))
		return TRUE;
	marker.position[0] = 1.0f;
	marker.position[1] = 0.5f;
	marker.position[2] = -1.0f;
	g_array_append_val(spawn, marker);
	marker.position[0] = 3.0f;
	g_array_append_val(spawn, marker);
	marker.position[0] = 5.0f;
	g_array_append_val(item, marker);
	return TRUE;
}

static void
fx_setup(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(LfNewGameOptions) options = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *guide = NULL;

	(void)data;
	lf_ts_world_setup(&f->world);
	lf_td_rm_rf(f->world.arena2);
	g_clear_pointer(&f->world.arena2, g_free);
	f->world.arena2 = lf_tl_make_spaces_world(f->world.root);
	add_winter_textures(f->world.arena2);
	lf_tm_add_m3_data(f->world.arena2);
	lf_tm6_add_m6_data(f->world.arena2);
	g_clear_object(&f->world.vfs);
	f->world.vfs = lf_vfs_new(f->world.arena2);

	f->dfu = g_build_filename(f->world.root, "dfu", NULL);
	lf_tm6_write_quest_pack(f->dfu);
	guide = g_build_filename(f->dfu, "Quests", "TQGUIDE.txt", NULL);
	g_assert_true(g_file_set_contents(guide, quest_guide, -1, NULL));
	f->saves = g_build_filename(f->world.root, "saves", NULL);
	g_object_set(f->world.config, "start-cell-x", LF_TS_TOWN_X, "start-cell-y", LF_TS_TOWN_Y,
	             "start-in-dungeon", FALSE, "debug-seed", 7, "debug-fixed-dt", 1.0 / 60.0,
	             "saves-dir", f->saves, "quests-source", "dfu", "quests-dfu-path", f->dfu,
	             "quests-guidance", LF_QUEST_GUIDANCE_TIER_EXACT, NULL);

	f->session = lf_ts_world_new_session(&f->world);
	f->machine = lf_session_get_quest_machine(f->session);
	f->qworld = lf_session_get_quest_world(f->session);
	f->guidance = lf_quest_guidance_get_for_session(f->session);
	g_assert_nonnull(f->guidance);
	g_assert_true(lf_quest_guidance_attach(f->session) == f->guidance);
	lf_quest_session_world_set_sites_funcs(f->qworld, fake_buildings, fake_dungeon, NULL);

	options = lf_new_game_options_new_from_config(f->world.config);
	g_assert_true(lf_new_game_start(f->session, options, &error));
	g_assert_no_error(error);
	g_assert_true(lf_session_run_headless(f->session, 2, &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_world_get_space(lf_session_get_world(f->session)), ==, LF_SPACE_EXTERIOR);
}

static void
fx_teardown(
	Fx            *f,
	gconstpointer  data
){
	(void)data;
	g_clear_object(&f->session);
	g_clear_pointer(&f->dfu, g_free);
	g_clear_pointer(&f->saves, g_free);
	lf_ts_world_teardown(&f->world);
}

static void
run(
	Fx    *f,
	guint  frames
){
	g_autoptr(GError) error = NULL;

	g_assert_true(lf_session_run_headless(f->session, frames, &error));
	g_assert_no_error(error);
}

static guint64
start(
	Fx          *f,
	const gchar *name
){
	g_autoptr(GError) error = NULL;
	guint64 uid;

	uid = lf_quest_machine_start_quest_by_name(f->machine, name, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(uid, >, 0);
	return uid;
}

static void
enter_building(
	Fx                   *f,
	const LfQuestBinding *b
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfLocation) town = NULL;
	guint bx;
	guint by;
	guint record;

	g_assert_cmpint(b->site_kind, ==, LF_QUEST_SITE_BUILDING);
	town = lf_maps_file_get_location(lf_world_get_maps(lf_session_get_world(f->session)),
	                                 (guint)b->region, (guint)b->location, &error);
	g_assert_no_error(error);
	lf_building_directory_split_key(b->building, &bx, &by, &record);
	g_assert_true(lf_world_enter_building(lf_session_get_world(f->session), town, bx, by, record, -1,
	                                      &error));
	g_assert_no_error(error);
	run(f, 12);
}

static void
leave(Fx *f)
{
	g_autoptr(GError) error = NULL;

	g_assert_true(lf_world_exit_interior(lf_session_get_world(f->session), &error));
	g_assert_no_error(error);
	run(f, 12);
}

static void
enter_keep(Fx *f)
{
	g_autoptr(LfLocation) keep = NULL;
	g_autoptr(GError) error = NULL;

	keep = lf_maps_file_get_location(lf_world_get_maps(lf_session_get_world(f->session)), 0, 1, &error);
	g_assert_no_error(error);
	g_assert_true(lf_world_enter_dungeon(lf_session_get_world(f->session), keep, FALSE, &error));
	g_assert_no_error(error);
	run(f, 12);
}

/* --- the waypoint in a town --- */

static void
test_session_town(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(LfQuestWaypoint) w = NULL;
	const LfQuestBinding *inn;
	const LfQuestBinding *home;
	LfNpc *keeper;
	gfloat feet[3];
	guint64 uid;

	(void)data;
	uid = start(f, "TQTOWN");
	run(f, 12);
	inn = lf_quest_machine_get_binding(f->machine, uid, "inn");
	home = lf_quest_machine_get_binding(f->machine, uid, "home");
	g_assert_true(lf_quest_guidance_is_tracked(f->guidance, uid));
	g_assert_cmpuint(lf_quest_guidance_get_focus(f->guidance), ==, uid);

	/* the note lies at the house first (placed there, not carried): found there */
	w = lf_quest_guidance_get_waypoint(f->guidance, 0);
	g_assert_nonnull(w);
	g_assert_cmpint(w->kind, ==, LF_QUEST_OBJECTIVE_FIND_ITEM);
	g_assert_cmpstr(w->label, ==, home->name);
	g_clear_pointer(&w, lf_quest_waypoint_free);
	/* carried: the delivery */
	lf_quest_world_give_item(lf_quest_machine_get_world(f->machine), lf_quest_machine_get_quest(f->machine, uid), uid,
	                         (guint)lf_quest_find_resource(lf_quest_machine_get_quest(f->machine, uid), "note"), -1,
	                         LF_QUEST_GIVE_PC_SILENTLY);

	/* outside in the town: the inn's door */
	w = lf_quest_guidance_get_waypoint(f->guidance, 0);
	g_assert_nonnull(w);
	g_assert_cmpuint(w->uid, ==, uid);
	g_assert_cmpint(w->kind, ==, LF_QUEST_OBJECTIVE_DELIVER);
	g_assert_cmpint(w->step, ==, LF_QUEST_WAYPOINT_STEP_ENTER);
	g_assert_cmpstr(w->label, ==, inn->name);
	g_assert_true(w->has_position);
	g_assert_cmpfloat(w->distance, >=, 0.0f);
	g_assert_cmpint(w->map_x, ==, LF_TS_TOWN_X);
	g_assert_nonnull(strstr(w->objective, "Bring"));
	g_clear_pointer(&w, lf_quest_waypoint_free);

	/* the town tier: the town only */
	lf_quest_guidance_set_character_tier(f->guidance, LF_QUEST_GUIDANCE_TIER_TOWN);
	w = lf_quest_guidance_get_waypoint(f->guidance, uid);
	g_assert_cmpint(w->step, ==, LF_QUEST_WAYPOINT_STEP_AREA);
	g_assert_false(w->has_position);
	g_assert_cmpstr(w->label, ==, LF_TS_TOWN_NAME);
	g_clear_pointer(&w, lf_quest_waypoint_free);
	/* the journal tier: nothing */
	lf_quest_guidance_set_character_tier(f->guidance, LF_QUEST_GUIDANCE_TIER_JOURNAL);
	w = lf_quest_guidance_get_waypoint(f->guidance, uid);
	g_assert_cmpint(w->step, ==, LF_QUEST_WAYPOINT_STEP_NONE);
	g_clear_pointer(&w, lf_quest_waypoint_free);
	lf_quest_guidance_set_character_tier(f->guidance, -1);

	/* in another building of the town: out first */
	enter_building(f, home);
	w = lf_quest_guidance_get_waypoint(f->guidance, uid);
	g_assert_cmpint(w->step, ==, LF_QUEST_WAYPOINT_STEP_EXIT);
	g_assert_cmpstr(w->label, ==, "Exit");
	g_clear_pointer(&w, lf_quest_waypoint_free);
	leave(f);

	/* in the inn: the innkeeper himself */
	enter_building(f, inn);
	keeper = lf_npc_manager_find(lf_session_get_npcs(f->session),
	                             LF_QUEST_PERSON_LOAD_ID(uid, (guint)lf_quest_find_resource(
	                                 lf_quest_machine_get_quest(f->machine, uid), "keeper")));
	g_assert_nonnull(keeper);
	lf_npc_get_position(keeper, feet);
	w = lf_quest_guidance_get_waypoint(f->guidance, uid);
	g_assert_cmpint(w->step, ==, LF_QUEST_WAYPOINT_STEP_TARGET);
	g_assert_true(w->has_target);
	g_assert_cmpfloat_with_epsilon(w->target[0], feet[0], 1e-4);
	g_assert_cmpfloat_with_epsilon(w->target[2], feet[2], 1e-4);
	g_assert_true(w->has_position);
	g_assert_cmpstr(w->label, ==, lf_npc_get_name(keeper));
	g_clear_pointer(&w, lf_quest_waypoint_free);

	/* the exact tier marks the inn on the town map; town and journal do not */
	{
		g_autoptr(GArray) keys = NULL;

		keys = lf_quest_guidance_get_building_marks(f->guidance, inn->region, inn->location);
		g_assert_cmpuint(keys->len, >=, 1);
		g_assert_cmpint(g_array_index(keys, gint, 0), ==, inn->building);
		g_clear_pointer(&keys, g_array_unref);
		lf_quest_guidance_set_character_tier(f->guidance, LF_QUEST_GUIDANCE_TIER_TOWN);
		keys = lf_quest_guidance_get_building_marks(f->guidance, inn->region, inn->location);
		g_assert_cmpuint(keys->len, ==, 0);
		g_clear_pointer(&keys, g_array_unref);
		/* ... unless the player asked where it is: always marked then */
		g_assert_true(lf_quest_guidance_mark_asked(f->guidance, uid,
		              (guint)lf_quest_find_resource(lf_quest_machine_get_quest(f->machine, uid), "inn")));
		keys = lf_quest_guidance_get_building_marks(f->guidance, inn->region, inn->location);
		g_assert_cmpuint(keys->len, ==, 1);
		g_assert_true(lf_building_directory_is_discovered(lf_session_get_buildings(f->session),
		                                                  inn->building));
		lf_quest_guidance_set_character_tier(f->guidance, -1);
	}
}

/* --- across the map and into a dungeon --- */

static void
test_session_dungeon(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(LfQuestWaypoint) w = NULL;
	g_autoptr(GPtrArray) objectives = NULL;
	guint64 uid;
	guint64 town;

	(void)data;
	/* a town quest of Sentinel Docks (local places bind where it starts) */
	town = start(f, "TQTOWN");
	uid = start(f, "TQGUIDE");
	run(f, 12);
	g_assert_true(lf_quest_guidance_set_focus(f->guidance, uid));

	/* in Sentinel Docks, the keep is the next map pixel: travel there */
	w = lf_quest_guidance_get_waypoint(f->guidance, 0);
	g_assert_nonnull(w);
	g_assert_cmpuint(w->uid, ==, uid);
	g_assert_cmpint(w->step, ==, LF_QUEST_WAYPOINT_STEP_TRAVEL);
	g_assert_cmpstr(w->label, ==, LF_TS_DUNGEON_NAME);
	g_assert_true(w->has_position);
	g_assert_cmpint(w->map_x, ==, LF_TS_DUNGEON_X);
	g_assert_cmpfloat(w->distance, >, 10.0f);
	g_clear_pointer(&w, lf_quest_waypoint_free);

	/* the rats' and the place's objectives, the place's first */
	objectives = lf_quest_guidance_get_objectives(f->guidance, uid);
	g_assert_cmpuint(objectives->len, ==, 2);
	g_assert_cmpint(((const LfQuestObjective *)g_ptr_array_index(objectives, 0))->kind, ==,
	                LF_QUEST_OBJECTIVE_GO_TO);
	g_clear_pointer(&objectives, g_ptr_array_unref);

	/* in the dungeon: the place is reached, the waypoint is a rat */
	enter_keep(f);
	g_assert_true(lf_quest_machine_is_task_set(f->machine, uid, "there"));
	w = lf_quest_guidance_get_waypoint(f->guidance, uid);
	g_assert_cmpint(w->kind, ==, LF_QUEST_OBJECTIVE_DEFEAT);
	g_assert_cmpint(w->step, ==, LF_QUEST_WAYPOINT_STEP_TARGET);
	g_assert_true(w->has_target);
	g_assert_true(w->has_position);
	g_clear_pointer(&w, lf_quest_waypoint_free);

	/* the town's quest while in the dungeon: out by the exit */
	w = lf_quest_guidance_get_waypoint(f->guidance, town);
	g_assert_cmpint(w->step, ==, LF_QUEST_WAYPOINT_STEP_EXIT);
	g_clear_pointer(&w, lf_quest_waypoint_free);

	/* repair: the rats are gone (removed with the space's enemies), so they come back */
	{
		LfEntityManager *entities;
		guint before;
		guint i;

		entities = lf_session_get_entities(f->session);
		for (i = lf_entity_manager_get_count(entities); i > 0; i--) {
			LfEntity *entity;
			guint64 foe_uid;

			entity = lf_entity_manager_get_entity(entities, i - 1);
			if (lf_quest_session_world_find_foe(f->qworld, lf_entity_get_load_id(entity), &foe_uid, NULL) &&
			    foe_uid == uid)
				lf_entity_manager_remove(entities, entity);
		}
		w = lf_quest_guidance_get_waypoint(f->guidance, uid);
		g_assert_cmpint(w->step, ==, LF_QUEST_WAYPOINT_STEP_HERE);
		g_clear_pointer(&w, lf_quest_waypoint_free);
		before = lf_entity_manager_get_count(entities);
		g_assert_cmpuint(lf_quest_guidance_repair(f->guidance), >=, 2);
		g_assert_cmpuint(lf_entity_manager_get_count(entities), ==, before + 2);
		w = lf_quest_guidance_get_waypoint(f->guidance, uid);
		g_assert_cmpint(w->step, ==, LF_QUEST_WAYPOINT_STEP_TARGET);
	}
}

/* --- hooks --- */

typedef struct {
	guint tracked;
	guint heralds;
	gboolean deny;
	gboolean consume;
} Hooked;

static gboolean
on_tracked_hook(
	LfHookEvent *event,
	gpointer     user_data
){
	(void)event;
	((Hooked *)user_data)->tracked++;
	return FALSE;
}

static gboolean
on_abandoned_hook(
	LfHookEvent *event,
	gpointer     user_data
){
	if (((Hooked *)user_data)->deny)
		lf_hook_event_vote(event, LF_HOOK_DECISION_DENY);
	return FALSE;
}

static gboolean
on_herald_hook(
	LfHookEvent *event,
	gpointer     user_data
){
	g_assert_nonnull(lf_hook_event_get_string(event, "text"));
	((Hooked *)user_data)->heralds++;
	return ((Hooked *)user_data)->consume;
}

static void
count_herald(
	LfQuestGuidance   *guidance,
	guint64            uid,
	LfQuestHeraldKind  kind,
	const gchar       *text,
	gpointer           user_data
){
	(void)guidance;
	(void)uid;
	(void)kind;
	(void)text;
	(*(guint *)user_data)++;
}

static void
test_session_hooks(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfHookBus *hooks;
	Hooked hooked = { 0, 0, FALSE, TRUE };
	guint signalled;
	guint64 uid;

	(void)data;
	hooks = lf_session_get_hooks(f->session);
	lf_hook_bus_connect(hooks, LF_HOOK_QUEST_TRACKED, on_tracked_hook, &hooked, NULL, 0);
	lf_hook_bus_connect(hooks, LF_HOOK_QUEST_ABANDONED, on_abandoned_hook, &hooked, NULL, 0);
	lf_hook_bus_connect(hooks, LF_HOOK_QUEST_HERALD, on_herald_hook, &hooked, NULL, 0);
	signalled = 0;
	g_signal_connect(f->guidance, "herald", G_CALLBACK(count_herald), &signalled);

	uid = start(f, "TQTOWN");
	run(f, 12);
	/* auto-tracked, announced through the hook (consumed: no signal) */
	g_assert_cmpuint(hooked.tracked, ==, 1);
	g_assert_cmpuint(hooked.heralds, ==, 1);
	g_assert_cmpuint(signalled, ==, 0);

	/* a handler denies the abandon */
	hooked.deny = TRUE;
	g_assert_false(lf_quest_guidance_abandon(f->guidance, uid, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_false(lf_quest_machine_is_suspended(f->machine, uid));
	hooked.deny = FALSE;
	g_assert_true(lf_quest_guidance_abandon(f->guidance, uid, &error));
	g_assert_no_error(error);
	/* untracked by the abandon */
	g_assert_cmpuint(hooked.tracked, ==, 2);

	/* not consumed: the signal shows it */
	hooked.consume = FALSE;
	g_assert_true(lf_quest_guidance_reclaim(f->guidance, uid, &error));
	lf_quest_machine_end_quest(f->machine, uid);
	run(f, 12);
	g_assert_cmpuint(signalled, ==, 1);
}

/* --- asked about in talk --- */

static void
test_session_asked(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(LfHookEvent) event = NULL;
	g_autoptr(GArray) keys = NULL;
	const LfQuestBinding *home;
	guint64 uid;

	(void)data;
	uid = start(f, "TQTOWN");
	run(f, 12);
	home = lf_quest_machine_get_binding(f->machine, uid, "home");
	lf_quest_guidance_set_character_tier(f->guidance, LF_QUEST_GUIDANCE_TIER_JOURNAL);

	/* the talk system's topic hook names the place: it is marked */
	event = lf_hook_event_new(LF_HOOK_TOPIC_ASKED);
	lf_hook_event_set_int(event, "quest-uid", (gint64)uid);
	lf_hook_event_set_string(event, "caption", home->name);
	lf_hook_event_set_string(event, "question", "quest-location");
	lf_hook_bus_emit(lf_session_get_hooks(f->session), event);
	g_assert_true(lf_quest_guidance_is_asked(f->guidance, uid,
	              (guint)lf_quest_find_resource(lf_quest_machine_get_quest(f->machine, uid), "home")));
	keys = lf_quest_guidance_get_building_marks(f->guidance, home->region, home->location);
	g_assert_cmpuint(keys->len, ==, 1);
	g_assert_cmpint(g_array_index(keys, gint, 0), ==, home->building);
	/* another town has none */
	g_clear_pointer(&keys, g_array_unref);
	keys = lf_quest_guidance_get_building_marks(f->guidance, home->region, home->location + 1);
	g_assert_cmpuint(keys->len, ==, 0);
}

/* --- the save section --- */

static void
test_session_save(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autofree guint64 *tracked = NULL;
	LfSaveGame *save;
	guint64 town;
	guint64 keep;
	guint n;

	(void)data;
	save = lf_session_get_save_game(f->session);
	town = start(f, "TQTOWN");
	keep = start(f, "TQGUIDE");
	run(f, 12);
	g_assert_true(lf_quest_guidance_set_focus(f->guidance, keep));
	g_assert_true(lf_quest_guidance_abandon(f->guidance, town, &error));
	g_assert_no_error(error);
	lf_quest_guidance_set_character_tier(f->guidance, LF_QUEST_GUIDANCE_TIER_TOWN);
	g_assert_cmpuint(lf_save_game_get_section_version(save, LF_QUEST_GUIDANCE_SAVE_SECTION), ==, 1);
	g_assert_true(lf_save_game_save(save, "guided", LF_SAVE_KIND_MANUAL, NULL, &error));
	g_assert_no_error(error);

	/* a new game forgets it, the load brings it back with the suspension */
	lf_hook_bus_emit_simple(lf_session_get_hooks(f->session), LF_HOOK_NEW_GAME);
	g_assert_false(lf_quest_guidance_is_abandoned(f->guidance, town));
	g_assert_cmpint(lf_quest_guidance_get_character_tier(f->guidance), ==, -1);
	g_assert_true(lf_save_game_load(save, "guided", &error));
	g_assert_no_error(error);
	run(f, 2);
	g_assert_true(lf_quest_guidance_is_abandoned(f->guidance, town));
	g_assert_true(lf_quest_machine_is_suspended(f->machine, town));
	g_assert_cmpint(lf_quest_guidance_get_character_tier(f->guidance), ==, LF_QUEST_GUIDANCE_TIER_TOWN);
	tracked = lf_quest_guidance_get_tracked(f->guidance, &n);
	g_assert_cmpuint(n, ==, 1);
	g_assert_cmpuint(tracked[0], ==, keep);
	/* loaded quests are not announced again */
	g_assert_cmpuint(lf_quest_guidance_get_focus(f->guidance), ==, keep);
}

/* --- the hook points (append-only after the M7 points) --- */

static void
test_hook_points(void)
{
	static const struct {
		LfHookPoint      point;
		const gchar     *nick;
		LfHookReduction  reduction;
	} expected[] = {
		{ LF_HOOK_QUEST_TRACKED, "quest-tracked", LF_HOOK_REDUCTION_BROADCAST },
		{ LF_HOOK_QUEST_ABANDONED, "quest-abandoned", LF_HOOK_REDUCTION_DECISION },
		{ LF_HOOK_QUEST_HERALD, "quest-herald", LF_HOOK_REDUCTION_CONSUMABLE }
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS(expected); i++) {
		gint value;

		g_assert_cmpstr(lf_enum_to_nick(LF_TYPE_HOOK_POINT, (gint)expected[i].point), ==,
		                expected[i].nick);
		g_assert_true(lf_enum_from_nick(LF_TYPE_HOOK_POINT, expected[i].nick, &value));
		g_assert_cmpint(value, ==, (gint)expected[i].point);
		g_assert_cmpint(lf_hook_point_get_reduction(expected[i].point), ==, expected[i].reduction);
	}
	g_assert_cmpint(LF_HOOK_QUEST_TRACKED, ==, LF_HOOK_GAME_COMPLETED + 1);
	g_assert_cmpint(LF_HOOK_QUEST_ABANDONED, ==, LF_HOOK_QUEST_TRACKED + 1);
	g_assert_cmpint(LF_HOOK_QUEST_HERALD, ==, LF_HOOK_QUEST_ABANDONED + 1);
	g_assert_cmpint(LF_HOOK_QUEST_HERALD, <, LF_HOOK_LAST);
}

int
main(
	int    argc,
	char **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/quest-guidance/hook-points", test_hook_points);
	g_test_add_func("/quest-guidance/objectives/collect", test_objectives_collect);
	g_test_add_func("/quest-guidance/objectives/item", test_objectives_item);
	g_test_add_func("/quest-guidance/objectives/two-items", test_objectives_two_items);
	g_test_add_func("/quest-guidance/objectives/muted", test_objectives_muted);
	g_test_add_func("/quest-guidance/objectives/court-delivery", test_objectives_court_delivery);
	g_test_add_func("/quest-guidance/objectives/reached", test_objectives_reached);
	g_test_add_func("/quest-guidance/objectives/inert", test_objectives_inert);
	g_test_add_func("/quest-guidance/objectives/court", test_objectives_court);
	g_test_add_func("/quest-guidance/objectives/court-gate", test_objectives_court_gate);
	g_test_add_func("/quest-guidance/log/filters", test_log_filters);
	g_test_add_func("/quest-guidance/tracking", test_tracking);
	g_test_add_func("/quest-guidance/abandon-reclaim", test_abandon_reclaim);
	g_test_add_func("/quest-guidance/herald", test_herald);
	g_test_add_func("/quest-guidance/tiers", test_tiers);
	g_test_add_func("/quest-guidance/save-state", test_save_state);
	g_test_add("/quest-guidance/session/town", Fx, NULL, fx_setup, test_session_town, fx_teardown);
	g_test_add("/quest-guidance/session/dungeon", Fx, NULL, fx_setup, test_session_dungeon, fx_teardown);
	g_test_add("/quest-guidance/session/hooks", Fx, NULL, fx_setup, test_session_hooks, fx_teardown);
	g_test_add("/quest-guidance/session/asked", Fx, NULL, fx_setup, test_session_asked, fx_teardown);
	g_test_add("/quest-guidance/session/save", Fx, NULL, fx_setup, test_session_save, fx_teardown);

	return g_test_run();
}
