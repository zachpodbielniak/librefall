/*
 * test-world-quests.c - world quest boards, objectives, rewards, guidance (M13, U13.2)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hermetic: the headless cases use the synthetic MAPS.BSA of
 * fixtures/lf-test-maps.c; the session cases the synthetic world of
 * fixtures/lf-test-session.c with fixtures/lf-test-m3.c's monsters and
 * items, the player outside Sentinel Docks.  Covered: the built-in and
 * a mod's templates and every refusal of the reader; deterministic
 * rolling (same seed, same boards; another seed, other boards), board
 * size, expiry and replacement (one and several generations), taking up
 * and its refusals; the emissary's count, bonus and day; rewards that
 * need no session; the save state round trip and its refusals; on a
 * session every objective kind completing (kill, gather, rescue,
 * escort, deliver, clear a camp, defend) with its rewards and hooks;
 * the quest log, the map marks and the 3D waypoint pointing at the
 * objective; a save and load mid-objective; the board window; and
 * lf.worldquests from Lua.
 */

#include <librefall.h>
#include <libregnum.h>
#include <math.h>
#include <string.h>

#include "fixtures/lf-test-maps.h"
#include "fixtures/lf-test-m3.h"
#include "fixtures/lf-test-session.h"

/* one template of each kind, region 0 only, without climates */
#define KIND_YAML(id, kind, extra) \
	"version: 1\n" \
	"templates:\n" \
	"  - id: " id "\n" \
	"    kind: " kind "\n" \
	"    title: Test " id "\n" \
	"    text: Deal with %s\n" \
	"    target: Testy\n" \
	"    regions: [0]\n" \
	"    hours: [2, 2]\n" \
	extra \
	"    rewards:\n" \
	"      - { kind: gold, amount: 75 }\n"

/* the same kill, up for two weeks */
#define LONG_KILL_YAML \
	"version: 1\n" \
	"templates:\n" \
	"  - { id: long, kind: kill, title: Test long, text: Deal with %s, target: Testy, regions: [0],\n" \
	"      hours: [336, 336], foes: [0], rewards: [ { kind: gold, amount: 75 } ] }\n"

/* =========================================================================
 * Templates
 * ========================================================================= */

static void
test_templates_builtin(void)
{
	g_autoptr(GPtrArray) templates = NULL;
	g_autoptr(GError) error = NULL;
	gboolean kinds[LF_WORLD_QUEST_KIND_DEFEND + 1];
	gboolean rewards[LF_WORLD_QUEST_REWARD_ACHIEVEMENT + 1];
	guint i;

	templates = lf_world_quest_templates_parse(lf_world_quest_templates_builtin_text(), -1, "builtin", &error);
	g_assert_no_error(error);
	g_assert_nonnull(templates);
	g_assert_cmpuint(templates->len, >=, 14);
	memset(kinds, 0, sizeof(kinds));
	memset(rewards, 0, sizeof(rewards));
	for (i = 0; i < templates->len; i++) {
		LfWorldQuestTemplate *t;
		guint r;

		t = (LfWorldQuestTemplate *)g_ptr_array_index(templates, i);
		kinds[t->kind] = TRUE;
		g_assert_cmpstr(t->owner, ==, "builtin");
		g_assert_cmpint(t->min_hours, <=, t->max_hours);
		g_assert_cmpuint(t->rewards->len, >, 0);
		for (r = 0; r < t->rewards->len; r++)
			rewards[((LfWorldQuestReward *)g_ptr_array_index(t->rewards, r))->kind] = TRUE;
	}
	/* every kind and every reward type is used */
	for (i = 0; i <= LF_WORLD_QUEST_KIND_DEFEND; i++)
		g_assert_true(kinds[i]);
	for (i = 0; i <= LF_WORLD_QUEST_REWARD_ACHIEVEMENT; i++)
		g_assert_true(rewards[i]);
}

static void
test_templates_parse(void)
{
	static const struct {
		const gchar *text;
		const gchar *needle;
	} bad[] = {
		{ "version: 2\ntemplates: []\n", "version" },
		{ "version: 1\ntemplates: { a: 1 }\n", "list" },
		{ "version: 1\ntemplates:\n  - { kind: kill, title: X }\n", "no id" },
		{ "version: 1\ntemplates:\n  - { id: a, kind: dance, title: X }\n", "unknown kind" },
		{ "version: 1\ntemplates:\n  - { id: a, kind: kill }\n", "no title" },
		{ "version: 1\ntemplates:\n  - { id: a, kind: kill, title: X, hours: [8, 2] }\n", "hours" },
		{ "version: 1\ntemplates:\n  - { id: a, kind: kill, title: X, count: 0 }\n", "count" },
		{ "version: 1\ntemplates:\n  - { id: a, kind: kill, title: X, climates: [lava] }\n", "climates" },
		{ "version: 1\ntemplates:\n  - { id: a, kind: kill, title: X, foes: [orc] }\n", "not a number" },
		{ "version: 1\ntemplates:\n  - { id: a, kind: kill, title: X, item: [1] }\n", "item" },
		{ "version: 1\ntemplates:\n  - { id: a, kind: kill, title: X, rewards: [ { kind: fame } ] }\n",
		  "reward kind" },
		{ "version: 1\ntemplates:\n  - { id: a, kind: kill, title: X, rewards: [ { kind: gear, tier: shiny } ] }\n",
		  "tier" },
		{ "version: 1\ntemplates:\n  - { id: a, kind: kill, title: X, rewards: [ { kind: mount } ] }\n",
		  "needs an id" },
		{ "version: 1\ntemplates:\n  - { id: a, kind: kill, title: X, rewards: [ { kind: gold, amount: 0 } ] }\n",
		  "positive" },
		{ "version: 1\ntemplates:\n  - { id: a, kind: kill, title: X, rewards: [ { kind: gold, amount: 5, "
		  "chance: 2000 } ] }\n", "chance" },
		{ "version: 1\ntemplates:\n  - { id: a, kind: kill, title: X }\n  - { id: a, kind: kill, title: Y }\n",
		  "twice" },
		{ "version: 1\ntemplates: [ 5 ]\n", "mapping" },
		{ "{ unclosed", NULL },
	};
	g_autoptr(GPtrArray) good = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *text = NULL;
	LfWorldQuestTemplate *t;
	LfWorldQuestReward *reward;
	guint i;

	for (i = 0; i < G_N_ELEMENTS(bad); i++) {
		g_autoptr(GPtrArray) parsed = NULL;
		g_autoptr(GError) local = NULL;

		parsed = lf_world_quest_templates_parse(bad[i].text, -1, "mod", &local);
		g_assert_null(parsed);
		g_assert_error(local, LF_ERROR, LF_ERROR_INVALID_DATA);
		if (bad[i].needle != NULL && strstr(local->message, bad[i].needle) == NULL)
			g_error("case %u: \"%s\" lacks \"%s\"", i, local->message, bad[i].needle);
	}

	/* a full template: every field read */
	good = lf_world_quest_templates_parse(
		"version: 1\n"
		"templates:\n"
		"  - id: full\n"
		"    kind: clear-camp\n"
		"    title: Full\n"
		"    text: Clear %s now\n"
		"    target: the camp\n"
		"    regions: [1, 17]\n"
		"    climates: [desert, swamp]\n"
		"    factions: [41]\n"
		"    weight: 3\n"
		"    hours: [3, 9]\n"
		"    count: 5\n"
		"    foes: [7, 12]\n"
		"    item: [15, 2]\n"
		"    rewards:\n"
		"      - { kind: gear, tier: epic, chance: 250 }\n"
		"      - { kind: reputation, amount: -2, id: '41' }\n",
		-1, "mod", &error);
	g_assert_no_error(error);
	g_assert_cmpuint(good->len, ==, 1);
	t = (LfWorldQuestTemplate *)g_ptr_array_index(good, 0);
	g_assert_cmpstr(t->id, ==, "full");
	g_assert_cmpint(t->kind, ==, LF_WORLD_QUEST_KIND_CLEAR_CAMP);
	g_assert_cmpuint(t->regions->len, ==, 2);
	g_assert_cmpint(g_array_index(t->climates, gint, 1), ==, LF_CLIMATE_SWAMP);
	g_assert_cmpint(g_array_index(t->factions, gint, 0), ==, 41);
	g_assert_cmpint(t->weight, ==, 3);
	g_assert_cmpint(t->min_hours, ==, 3);
	g_assert_cmpint(t->max_hours, ==, 9);
	g_assert_cmpint(t->count, ==, 5);
	g_assert_cmpint(g_array_index(t->foes, gint, 1), ==, 12);
	g_assert_cmpint(t->item_group, ==, 15);
	g_assert_cmpint(t->item_index, ==, 2);
	reward = (LfWorldQuestReward *)g_ptr_array_index(t->rewards, 0);
	g_assert_cmpint(reward->tier, ==, LF_ITEM_TIER_EPIC);
	g_assert_cmpint(reward->chance, ==, 250);
	text = lf_world_quest_reward_describe(reward);
	g_assert_cmpstr(text, ==, "An epic piece of gear (25% chance)");
	g_clear_pointer(&text, g_free);
	text = lf_world_quest_template_format_text(t);
	g_assert_cmpstr(text, ==, "Clear the camp now");

	/* fits: regions, climates and factions; unknown (-1) fits any */
	g_assert_true(lf_world_quest_template_fits(t, 17, LF_CLIMATE_DESERT, 41));
	g_assert_true(lf_world_quest_template_fits(t, 1, -1, -1));
	g_assert_false(lf_world_quest_template_fits(t, 2, LF_CLIMATE_DESERT, 41));
	g_assert_false(lf_world_quest_template_fits(t, 1, LF_CLIMATE_WOODLANDS, 41));
	g_assert_false(lf_world_quest_template_fits(t, 1, LF_CLIMATE_DESERT, 40));
}

static void
test_templates_mods(void)
{
	g_autoptr(LfWorldQuests) wq = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(GPtrArray) all = NULL;
	guint before;

	wq = lf_world_quests_new(NULL, NULL, 1);
	all = lf_world_quests_get_templates(wq);
	before = all->len;
	g_assert_nonnull(lf_world_quests_find_template(wq, "grey-pelt"));
	g_assert_cmpuint(lf_world_quests_add_templates(wq, KIND_YAML("mod-kill", "kill", ""), "my-mod", &error), ==, 1);
	g_assert_no_error(error);
	g_assert_cmpstr(lf_world_quests_find_template(wq, "mod-kill")->owner, ==, "my-mod");
	/* an id loaded already refuses the whole document */
	g_assert_cmpuint(lf_world_quests_add_templates(wq, KIND_YAML("mod-kill", "kill", ""), "other", &error), ==, 0);
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_cmpuint(lf_world_quests_add_templates(wq, "version: 1\ntemplates: [ { id: x, kind: nope, title: X } ]\n",
	                                               "other", &error), ==, 0);
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_assert_null(lf_world_quests_find_template(wq, "x"));
	g_assert_cmpuint(lf_world_quests_remove_owner(wq, "my-mod"), ==, 1);
	g_assert_cmpuint(lf_world_quests_remove_owner(wq, "my-mod"), ==, 0);
	g_clear_pointer(&all, g_ptr_array_unref);
	all = lf_world_quests_get_templates(wq);
	g_assert_cmpuint(all->len, ==, before);
}

/* =========================================================================
 * Rolling, expiry, the emissary, the save state (headless)
 * ========================================================================= */

/* "template@map_x,map_y/expires" of every quest of a board */
static gchar *
board_signature(
	LfWorldQuests *wq,
	gint           region
){
	g_autoptr(GPtrArray) board = NULL;
	GString *text;
	guint i;

	board = lf_world_quests_get_board(wq, region);
	text = g_string_new(NULL);
	for (i = 0; i < board->len; i++) {
		LfWorldQuest *q;

		q = (LfWorldQuest *)g_ptr_array_index(board, i);
		g_string_append_printf(text, "%s@%d,%d/%.0f,%.0f/%" G_GUINT64_FORMAT ";", lf_world_quest_get_template(q)->id,
		                       lf_world_quest_get_spot(q)->map_x, lf_world_quest_get_spot(q)->map_y,
		                       lf_world_quest_get_spot(q)->world_x, lf_world_quest_get_spot(q)->world_z,
		                       lf_world_quest_get_expires(q));
	}
	return g_string_free(text, FALSE);
}

static void
test_rolling_deterministic(void)
{
	g_autoptr(LfMapsFile) maps = NULL;
	g_autoptr(LfWorldQuests) a = NULL;
	g_autoptr(LfWorldQuests) b = NULL;
	g_autoptr(LfWorldQuests) c = NULL;
	g_autoptr(GPtrArray) board = NULL;
	g_autoptr(GHashTable) seen = NULL;
	g_autofree gchar *sa = NULL;
	g_autofree gchar *sb = NULL;
	guint differ;
	guint64 seed;
	guint i;

	maps = lf_tm_open_fixture();
	a = lf_world_quests_new(NULL, maps, 1234);
	b = lf_world_quests_new(NULL, maps, 1234);
	g_assert_cmpuint(lf_world_quests_get_board_size(a), ==, 4);
	g_assert_true(lf_world_quests_roll_board(a, 0, 86400 * 3));
	g_assert_true(lf_world_quests_roll_board(b, 0, 86400 * 3));
	sa = board_signature(a, 0);
	sb = board_signature(b, 0);
	g_assert_cmpstr(sa, ==, sb);

	/* the board: four quests, different templates, spots in region 0's pixels */
	board = lf_world_quests_get_board(a, 0);
	g_assert_cmpuint(board->len, ==, 4);
	seen = g_hash_table_new(g_str_hash, g_str_equal);
	for (i = 0; i < board->len; i++) {
		LfWorldQuest *q;
		const LfWorldQuestSpot *spot;

		q = (LfWorldQuest *)g_ptr_array_index(board, i);
		spot = lf_world_quest_get_spot(q);
		g_assert_false(g_hash_table_contains(seen, lf_world_quest_get_template(q)->id));
		g_hash_table_add(seen, (gpointer)lf_world_quest_get_template(q)->id);
		g_assert_cmpint(spot->region, ==, 0);
		g_assert_cmpint(spot->slot, ==, (gint)i);
		g_assert_true(spot->map_y == 200 && (spot->map_x == 100 || spot->map_x == 101));
		g_assert_cmpint(lf_world_quest_get_state(q), ==, LF_WORLD_QUEST_STATE_OFFERED);
		g_assert_cmpuint(lf_world_quest_get_uid(q), >=, LF_QUEST_OBJECTIVE_SOURCE_UID_BASE);
		g_assert_cmpuint(lf_world_quest_get_started(q), ==, 86400 * 3);
		g_assert_cmpuint(lf_world_quest_get_expires(q) - lf_world_quest_get_started(q), >=,
		                 (guint64)lf_world_quest_get_template(q)->min_hours * 3600);
		g_assert_cmpuint(lf_world_quest_get_expires(q) - lf_world_quest_get_started(q), <=,
		                 (guint64)lf_world_quest_get_template(q)->max_hours * 3600);
		/* towns' quests stand at a town: Sentinel Docks */
		if (spot->location >= 0)
			g_assert_cmpstr(lf_world_quest_get_location_name(q), ==, "Sentinel Docks");
	}
	/* a region without locations has no board; nor does a bad index */
	g_assert_false(lf_world_quests_roll_board(a, 1, 0));
	g_assert_false(lf_world_quests_roll_board(a, -1, 0));
	g_assert_false(lf_world_quests_roll_board(a, 900, 0));
	/* region 2 rolls its own */
	g_assert_true(lf_world_quests_roll_board(a, 2, 86400 * 3));

	/* other seeds roll other boards (most of them) */
	differ = 0;
	for (seed = 1; seed <= 12; seed++) {
		g_autoptr(LfWorldQuests) other = NULL;
		g_autofree gchar *so = NULL;

		other = lf_world_quests_new(NULL, maps, seed * 7919);
		g_assert_true(lf_world_quests_roll_board(other, 0, 86400 * 3));
		so = board_signature(other, 0);
		if (g_strcmp0(so, sa) != 0)
			differ++;
	}
	g_assert_cmpuint(differ, >=, 10);
	/* and another day another board, for the same seed */
	c = lf_world_quests_new(NULL, maps, 1234);
	g_assert_true(lf_world_quests_roll_board(c, 0, 86400 * 9));
	{
		g_autofree gchar *sc = board_signature(c, 0);

		g_assert_cmpstr(sc, !=, sa);
	}
}

static void
test_rolling_config(void)
{
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(LfWorldQuests) wq = NULL;
	g_autoptr(GPtrArray) board = NULL;
	g_autoptr(LfMapsFile) maps = NULL;
	g_autoptr(GError) error = NULL;

	config = lf_config_new();
	maps = lf_tm_open_fixture();
	wq = lf_world_quests_new(config, maps, 5);
	/* off by default: a board rolls, but nothing is taken up */
	g_assert_false(lf_world_quests_is_enabled(wq));
	g_object_set(config, "worldquests-board-size", 2, NULL);
	g_assert_true(lf_world_quests_roll_board(wq, 0, 0));
	board = lf_world_quests_get_board(wq, 0);
	g_assert_cmpuint(board->len, ==, 2);
	g_assert_false(lf_world_quests_start(wq, lf_world_quest_get_uid((LfWorldQuest *)g_ptr_array_index(board, 0)),
	                                     &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_object_set(config, "worldquests-enabled", TRUE, NULL);
	g_assert_true(lf_world_quests_start(wq, lf_world_quest_get_uid((LfWorldQuest *)g_ptr_array_index(board, 0)),
	                                    &error));
	g_assert_no_error(error);
	/* the templates that fit: only a region-17 template can roll in 17... which has no locations here */
	g_assert_cmpuint(lf_world_quests_remove_owner(wq, LF_WORLD_QUESTS_BUILTIN_OWNER), >, 0);
	g_assert_cmpuint(lf_world_quests_add_templates(wq, "version: 1\ntemplates: [ { id: far, kind: kill, title: Far, "
	                                               "regions: [17] } ]\n", "t", &error), ==, 1);
	g_assert_false(lf_world_quests_roll_board(wq, 2, 0));
}

typedef struct {
	guint started;
	guint completed;
	guint expired;
	guint boards;
} Counts;

static void
count_started(
	LfWorldQuests *wq,
	LfWorldQuest  *quest,
	gpointer       user_data
){
	(void)wq;
	(void)quest;
	((Counts *)user_data)->started++;
}

static void
count_completed(
	LfWorldQuests *wq,
	LfWorldQuest  *quest,
	gpointer       user_data
){
	(void)wq;
	(void)quest;
	((Counts *)user_data)->completed++;
}

static void
count_expired(
	LfWorldQuests *wq,
	LfWorldQuest  *quest,
	gpointer       user_data
){
	(void)wq;
	g_assert_cmpint(lf_world_quest_get_state(quest), ==, LF_WORLD_QUEST_STATE_EXPIRED);
	((Counts *)user_data)->expired++;
}

static void
count_board(
	LfWorldQuests *wq,
	gint           region,
	gpointer       user_data
){
	(void)wq;
	(void)region;
	((Counts *)user_data)->boards++;
}

static void
connect_counts(
	LfWorldQuests *wq,
	Counts        *counts
){
	memset(counts, 0, sizeof(*counts));
	g_signal_connect(wq, "started", G_CALLBACK(count_started), counts);
	g_signal_connect(wq, "completed", G_CALLBACK(count_completed), counts);
	g_signal_connect(wq, "expired", G_CALLBACK(count_expired), counts);
	g_signal_connect(wq, "board-changed", G_CALLBACK(count_board), counts);
}

static void
test_expiry(void)
{
	g_autoptr(LfMapsFile) maps = NULL;
	g_autoptr(LfWorldQuests) wq = NULL;
	g_autoptr(LfWorldQuests) twin = NULL;
	g_autoptr(GPtrArray) board = NULL;
	g_autoptr(GPtrArray) after = NULL;
	g_autoptr(GError) error = NULL;
	LfWorldQuest *taken;
	LfWorldQuest *done;
	guint64 first_expiry;
	guint64 last_expiry;
	guint64 taken_uid;
	guint64 done_uid;
	Counts counts;
	guint i;

	maps = lf_tm_open_fixture();
	wq = lf_world_quests_new(NULL, maps, 99);
	connect_counts(wq, &counts);
	g_assert_true(lf_world_quests_roll_board(wq, 0, 1000));
	g_assert_cmpuint(counts.boards, ==, 1);
	board = lf_world_quests_get_board(wq, 0);
	first_expiry = G_MAXUINT64;
	last_expiry = 0;
	for (i = 0; i < board->len; i++) {
		first_expiry = MIN(first_expiry, lf_world_quest_get_expires((LfWorldQuest *)g_ptr_array_index(board, i)));
		last_expiry = MAX(last_expiry, lf_world_quest_get_expires((LfWorldQuest *)g_ptr_array_index(board, i)));
	}
	taken = (LfWorldQuest *)g_ptr_array_index(board, 0);
	done = (LfWorldQuest *)g_ptr_array_index(board, 1);
	taken_uid = lf_world_quest_get_uid(taken);
	done_uid = lf_world_quest_get_uid(done);

	/* taking up: twice refused, an unknown uid not found */
	g_assert_true(lf_world_quests_start(wq, taken_uid, &error));
	g_assert_no_error(error);
	g_assert_false(lf_world_quests_start(wq, taken_uid, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_false(lf_world_quests_start(wq, 42, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	g_assert_false(lf_world_quests_complete(wq, lf_world_quest_get_uid((LfWorldQuest *)g_ptr_array_index(board, 2)),
	                                        &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_true(lf_world_quests_start(wq, done_uid, NULL));
	g_assert_true(lf_world_quests_complete(wq, done_uid, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(counts.started, ==, 2);
	g_assert_cmpuint(counts.completed, ==, 1);
	/* a done quest stays on its slot until its time is up */
	g_assert_true(lf_world_quests_find(wq, done_uid) == done);
	g_assert_cmpint(lf_world_quest_get_state(done), ==, LF_WORLD_QUEST_STATE_COMPLETED);

	/* nothing runs out before the first expiry */
	g_assert_cmpuint(lf_world_quests_update(wq, first_expiry - 1), ==, 0);
	g_assert_cmpuint(counts.expired, ==, 0);

	/* the last expiry: every slot rolled its next generation, the taken one failed */
	g_assert_cmpuint(lf_world_quests_update(wq, last_expiry), >=, board->len);
	g_assert_cmpuint(counts.expired, ==, 1);
	g_assert_cmpint(lf_world_quest_get_state(taken), ==, LF_WORLD_QUEST_STATE_EXPIRED);
	g_assert_null(lf_world_quests_find(wq, taken_uid));
	g_assert_null(lf_world_quests_find(wq, done_uid));
	after = lf_world_quests_get_board(wq, 0);
	g_assert_cmpuint(after->len, ==, board->len);
	for (i = 0; i < after->len; i++) {
		LfWorldQuest *q;

		q = (LfWorldQuest *)g_ptr_array_index(after, i);
		g_assert_cmpint(lf_world_quest_get_state(q), ==, LF_WORLD_QUEST_STATE_OFFERED);
		g_assert_cmpuint(lf_world_quest_get_spot(q)->generation, >=, 1);
		/* a replacement appears when its predecessor expired */
		g_assert_cmpuint(lf_world_quest_get_started(q), <=, last_expiry);
		g_assert_cmpuint(lf_world_quest_get_expires(q), >, last_expiry);
	}
	g_assert_cmpuint(counts.boards, >=, 2);

	/* a long rest: several generations at once, and the result is the
	 * same as stepping through them */
	twin = lf_world_quests_new(NULL, maps, 99);
	g_assert_true(lf_world_quests_roll_board(twin, 0, 1000));
	g_assert_cmpuint(lf_world_quests_update(twin, last_expiry), >=, 4);
	g_assert_cmpuint(lf_world_quests_update(wq, 1000 + 86400 * 4), >=, 4);
	g_assert_cmpuint(lf_world_quests_update(twin, 1000 + 86400 * 4), >=, 4);
	{
		g_autofree gchar *x = board_signature(wq, 0);
		g_autofree gchar *y = board_signature(twin, 0);
		g_autoptr(GPtrArray) now = lf_world_quests_get_board(wq, 0);

		g_assert_cmpstr(x, ==, y);
		for (i = 0; i < now->len; i++)
			g_assert_cmpuint(lf_world_quest_get_spot((LfWorldQuest *)g_ptr_array_index(now, i))->generation, >=, 3);
	}
}

static void
test_emissary(void)
{
	g_autoptr(LfMapsFile) maps = NULL;
	g_autoptr(LfWorldQuests) wq = NULL;
	g_autoptr(GPtrArray) board = NULL;
	g_auto(GStrv) mounts = NULL;
	g_auto(GStrv) materials = NULL;
	g_autoptr(GError) error = NULL;
	guint i;

	maps = lf_tm_open_fixture();
	wq = lf_world_quests_new(NULL, maps, 3);
	/* every quest pays a mount and materials: the rewards that need no session */
	g_assert_cmpuint(lf_world_quests_remove_owner(wq, LF_WORLD_QUESTS_BUILTIN_OWNER), >, 0);
	g_assert_cmpuint(lf_world_quests_add_templates(wq,
		"version: 1\n"
		"templates:\n"
		"  - { id: a, kind: kill, title: A, hours: [24, 24], rewards: [ { kind: mount, id: ash-courser }, "
		"{ kind: materials, id: iron-ore, amount: 2 } ] }\n"
		"  - { id: b, kind: clear-camp, title: B, hours: [24, 24], rewards: [ { kind: mount, id: ash-courser }, "
		"{ kind: materials, id: iron-ore, amount: 2 } ] }\n"
		"  - { id: c, kind: gather, title: C, hours: [24, 24], rewards: [ { kind: mount, id: night-mare }, "
		"{ kind: materials, id: herbs, amount: 1 } ] }\n"
		"  - { id: d, kind: rescue, title: D, hours: [24, 24], rewards: [ { kind: gold, amount: 5 } ] }\n",
		"t", &error), ==, 4);
	g_assert_no_error(error);
	g_assert_cmpuint(lf_world_quests_get_emissary_count(wq), ==, 3);
	g_assert_true(lf_world_quests_roll_board(wq, 0, 100));
	lf_world_quests_update(wq, 100);
	board = lf_world_quests_get_board(wq, 0);
	g_assert_cmpuint(board->len, ==, 4);
	for (i = 0; i < board->len; i++)
		g_assert_true(lf_world_quests_start(wq, lf_world_quest_get_uid((LfWorldQuest *)g_ptr_array_index(board, i)),
		                                    NULL));
	for (i = 0; i < 2; i++)
		g_assert_true(lf_world_quests_complete(wq, lf_world_quest_get_uid((LfWorldQuest *)g_ptr_array_index(board, i)),
		                                       NULL));
	g_assert_cmpuint(lf_world_quests_get_emissary_progress(wq, 0), ==, 2);
	g_assert_false(lf_world_quests_is_emissary_paid(wq, 0));
	g_assert_true(lf_world_quests_complete(wq, lf_world_quest_get_uid((LfWorldQuest *)g_ptr_array_index(board, 2)),
	                                       NULL));
	g_assert_cmpuint(lf_world_quests_get_emissary_progress(wq, 0), ==, 3);
	g_assert_true(lf_world_quests_is_emissary_paid(wq, 0));
	/* once a day */
	g_assert_true(lf_world_quests_complete(wq, lf_world_quest_get_uid((LfWorldQuest *)g_ptr_array_index(board, 3)),
	                                       NULL));
	g_assert_cmpuint(lf_world_quests_get_emissary_progress(wq, 0), ==, 4);
	g_assert_true(lf_world_quests_is_emissary_paid(wq, 0));
	g_assert_cmpuint(lf_world_quests_get_emissary_progress(wq, 2), ==, 0);
	g_assert_cmpuint(lf_world_quests_get_completed_total(wq), ==, 4);

	/* the rewards without a session: mounts once each, materials summed */
	mounts = lf_world_quests_get_mounts(wq);
	g_assert_cmpuint(g_strv_length(mounts), ==, 2);
	g_assert_true(g_strv_contains((const gchar * const *)mounts, "ash-courser"));
	g_assert_true(g_strv_contains((const gchar * const *)mounts, "night-mare"));
	materials = lf_world_quests_get_materials(wq);
	g_assert_cmpstr(materials[0], ==, "herbs=1");
	g_assert_cmpstr(materials[1], ==, "iron-ore=4");

	/* a new day: the counts start again */
	lf_world_quests_update(wq, 86400 + 50);
	g_assert_cmpuint(lf_world_quests_get_emissary_day(wq), ==, 1);
	g_assert_cmpuint(lf_world_quests_get_emissary_progress(wq, 0), ==, 0);
	g_assert_false(lf_world_quests_is_emissary_paid(wq, 0));
}

static void
test_save_state(void)
{
	g_autoptr(LfMapsFile) maps = NULL;
	g_autoptr(LfWorldQuests) wq = NULL;
	g_autoptr(LfWorldQuests) back = NULL;
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GVariant) again = NULL;
	g_autoptr(GPtrArray) board = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *before = NULL;
	g_autofree gchar *after = NULL;
	LfWorldQuest *active;
	LfWorldQuest *restored;
	guint i;

	maps = lf_tm_open_fixture();
	wq = lf_world_quests_new(NULL, maps, 77);
	g_assert_true(lf_world_quests_roll_board(wq, 0, 500));
	g_assert_true(lf_world_quests_roll_board(wq, 2, 500));
	board = lf_world_quests_get_board(wq, 0);
	active = (LfWorldQuest *)g_ptr_array_index(board, 1);
	g_assert_true(lf_world_quests_start(wq, lf_world_quest_get_uid(active), NULL));
	lf_world_quest_objective_set_progress(lf_world_quest_get_objective(active),
	                                      lf_world_quest_objective_get_total(lf_world_quest_get_objective(active)) - 1);
	g_assert_true(lf_world_quests_start(wq, lf_world_quest_get_uid((LfWorldQuest *)g_ptr_array_index(board, 2)), NULL));
	g_assert_true(lf_world_quests_complete(wq, lf_world_quest_get_uid((LfWorldQuest *)g_ptr_array_index(board, 2)),
	                                       NULL));
	state = g_variant_ref_sink(lf_world_quests_save_state(wq));
	before = board_signature(wq, 0);

	/* --- round trip --- */
	back = lf_world_quests_new(NULL, maps, 1);
	g_assert_true(lf_world_quests_restore_state(back, state, &error));
	g_assert_no_error(error);
	after = board_signature(back, 0);
	g_assert_cmpstr(before, ==, after);
	g_assert_cmpuint(lf_world_quests_get_seed(back), ==, 77);
	restored = lf_world_quests_find(back, lf_world_quest_get_uid(active));
	g_assert_nonnull(restored);
	g_assert_cmpint(lf_world_quest_get_state(restored), ==, LF_WORLD_QUEST_STATE_ACTIVE);
	g_assert_cmpint(lf_world_quest_objective_get_progress(lf_world_quest_get_objective(restored)), ==,
	                lf_world_quest_objective_get_progress(lf_world_quest_get_objective(active)));
	g_assert_cmpint(lf_world_quest_get_state(lf_world_quests_find(back,
	                lf_world_quest_get_uid((LfWorldQuest *)g_ptr_array_index(board, 2)))), ==,
	                LF_WORLD_QUEST_STATE_COMPLETED);
	g_assert_cmpuint(lf_world_quests_get_completed_total(back), ==, 1);
	g_assert_cmpuint(lf_world_quests_get_emissary_progress(back, 0), ==, 1);
	{
		g_autoptr(GArray) regions = lf_world_quests_get_regions(back);

		g_assert_cmpuint(regions->len, ==, 2);
	}
	again = g_variant_ref_sink(lf_world_quests_save_state(back));
	g_assert_true(g_variant_equal(state, again));
	/* both roll the same next generations: the seed and the serial came along */
	lf_world_quests_update(wq, 500 + 86400 * 2);
	lf_world_quests_update(back, 500 + 86400 * 2);
	{
		g_autofree gchar *x = board_signature(wq, 0);
		g_autofree gchar *y = board_signature(back, 0);

		g_assert_cmpstr(x, ==, y);
	}

	/* --- refusals change nothing --- */
	{
		g_autoptr(GVariant) bad = NULL;
		g_autoptr(GVariant) now = NULL;
		g_autoptr(GVariant) not_a_state = g_variant_ref_sink(g_variant_new_int32(3));
		GVariantDict dict;

		g_assert_false(lf_world_quests_restore_state(back, not_a_state, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
		g_clear_error(&error);
		/* a newer layout */
		g_variant_dict_init(&dict, state);
		g_variant_dict_insert(&dict, "version", "u", 3);
		bad = g_variant_ref_sink(g_variant_dict_end(&dict));
		g_assert_false(lf_world_quests_restore_state(back, bad, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
		g_clear_error(&error);
		g_clear_pointer(&bad, g_variant_unref);
		/* a malformed quest */
		g_variant_dict_init(&dict, state);
		{
			GVariantBuilder boards;
			GVariantBuilder slots;
			GVariantDict board_dict;
			GVariantDict quest;

			g_variant_dict_init(&quest, NULL);
			g_variant_dict_insert(&quest, "uid", "t", (guint64)5);
			g_variant_builder_init(&slots, G_VARIANT_TYPE("a(uv)"));
			g_variant_builder_add(&slots, "(uv)", 0, g_variant_dict_end(&quest));
			g_variant_dict_init(&board_dict, NULL);
			g_variant_dict_insert(&board_dict, "region", "i", 0);
			g_variant_dict_insert_value(&board_dict, "slots", g_variant_builder_end(&slots));
			g_variant_builder_init(&boards, G_VARIANT_TYPE("av"));
			g_variant_builder_add(&boards, "v", g_variant_dict_end(&board_dict));
			g_variant_dict_insert_value(&dict, "boards", g_variant_builder_end(&boards));
		}
		bad = g_variant_ref_sink(g_variant_dict_end(&dict));
		g_assert_false(lf_world_quests_restore_state(back, bad, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
		g_clear_error(&error);
		now = g_variant_ref_sink(lf_world_quests_save_state(back));
		{
			g_autofree gchar *x = board_signature(back, 0);
			g_autofree gchar *y = board_signature(wq, 0);

			g_assert_cmpstr(x, ==, y);
		}
	}

	/* --- a template no longer loaded: its slot rolls again --- */
	{
		g_autoptr(LfWorldQuests) without = NULL;
		g_autoptr(GPtrArray) rows = NULL;

		without = lf_world_quests_new(NULL, maps, 1);
		g_assert_cmpuint(lf_world_quests_remove_owner(without, LF_WORLD_QUESTS_BUILTIN_OWNER), >, 0);
		g_assert_cmpuint(lf_world_quests_add_templates(without, KIND_YAML("only", "kill", ""), "t", NULL), ==, 1);
		g_assert_true(lf_world_quests_restore_state(without, state, &error));
		g_assert_no_error(error);
		rows = lf_world_quests_get_board(without, 0);
		g_assert_cmpuint(rows->len, ==, 4);
		for (i = 0; i < rows->len; i++)
			g_assert_cmpstr(lf_world_quest_get_template((LfWorldQuest *)g_ptr_array_index(rows, i))->id, ==, "only");
	}
}

/* =========================================================================
 * Session fixture
 * ========================================================================= */

typedef struct {
	LfTsWorld      world;
	LfSession     *session;
	LfWorldQuests *wq;
	guint          hooks[3];
	guint          hook_ids[3];
	gchar         *last_rewards;
	gboolean       last_emissary;
} Fx;

static gboolean
on_wq_hook(
	LfHookEvent *event,
	gpointer     user_data
){
	Fx *f;

	f = (Fx *)user_data;
	g_assert_nonnull(lf_hook_event_get_string(event, "template"));
	g_assert_nonnull(lf_hook_event_get_string(event, "title"));
	g_assert_cmpint(lf_hook_event_get_int(event, "uid", 0), >, 0);
	switch (lf_hook_event_get_point(event)) {
	case LF_HOOK_WORLD_QUEST_STARTED:
		f->hooks[0]++;
		break;
	case LF_HOOK_WORLD_QUEST_COMPLETED:
		f->hooks[1]++;
		g_free(f->last_rewards);
		f->last_rewards = g_strdup(lf_hook_event_get_string(event, "rewards"));
		f->last_emissary = lf_hook_event_get_boolean(event, "emissary", FALSE);
		break;
	case LF_HOOK_WORLD_QUEST_EXPIRED:
		f->hooks[2]++;
		break;
	default:
		g_assert_not_reached();
	}
	return FALSE;
}

static void
fx_setup(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(LfNewGameOptions) options = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *saves = NULL;

	(void)data;
	memset(f, 0, sizeof(*f));
	lf_ts_world_setup(&f->world);
	lf_tm_add_m3_data(f->world.arena2);
	saves = g_build_filename(f->world.root, "saves", NULL);
	g_object_set(f->world.config, "start-cell-x", LF_TS_TOWN_X, "start-cell-y", LF_TS_TOWN_Y,
	             "start-in-dungeon", FALSE, "debug-seed", 7, "debug-fixed-dt", 0.1, "saves-dir", saves,
	             "worldquests-enabled", TRUE, "worldquests-board-size", 1, "worldquests-auto-start", FALSE,
	             "quests-guidance", LF_QUEST_GUIDANCE_TIER_EXACT, "debug-god-mode", TRUE, NULL);
	f->session = lf_ts_world_new_session(&f->world);
	f->wq = lf_world_quests_get_for_session(f->session);
	g_assert_nonnull(f->wq);
	g_assert_true(lf_world_quests_attach(f->session) == f->wq);
	g_assert_true(lf_world_quests_get_session(f->wq) == f->session);
	f->hook_ids[0] = lf_hook_bus_connect_full(f->world.hooks, LF_HOOK_WORLD_QUEST_STARTED, "test", on_wq_hook, f,
	                                          NULL, 0);
	f->hook_ids[1] = lf_hook_bus_connect_full(f->world.hooks, LF_HOOK_WORLD_QUEST_COMPLETED, "test", on_wq_hook, f,
	                                          NULL, 0);
	f->hook_ids[2] = lf_hook_bus_connect_full(f->world.hooks, LF_HOOK_WORLD_QUEST_EXPIRED, "test", on_wq_hook, f,
	                                          NULL, 0);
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
	g_free(f->last_rewards);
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

static LfEntity *
player(Fx *f)
{
	return LF_ENTITY(lf_session_get_player(f->session));
}

/*
 * only:
 * The boards draw from @yaml alone: the player's region rolls its board
 * of one now, and its quest is returned (taken up when @start).
 */
static LfWorldQuest *
only(
	Fx          *f,
	const gchar *yaml,
	gboolean     start
){
	g_autoptr(GPtrArray) board = NULL;
	g_autoptr(GError) error = NULL;
	LfWorldQuest *quest;

	lf_world_quests_remove_owner(f->wq, LF_WORLD_QUESTS_BUILTIN_OWNER);
	g_assert_cmpuint(lf_world_quests_add_templates(f->wq, yaml, "test", &error), ==, 1);
	g_assert_no_error(error);
	lf_world_quests_reset(f->wq);
	run(f, 1);
	board = lf_world_quests_get_board(f->wq, 0);
	g_assert_cmpuint(board->len, ==, 1);
	quest = (LfWorldQuest *)g_ptr_array_index(board, 0);
	g_assert_cmpint(lf_world_quest_get_state(quest), ==, LF_WORLD_QUEST_STATE_OFFERED);
	if (start) {
		g_assert_true(lf_world_quests_start(f->wq, lf_world_quest_get_uid(quest), &error));
		g_assert_no_error(error);
		g_assert_cmpuint(f->hooks[0], ==, 1);
	}
	return quest;
}

/* to the quest's spot: its map pixel, then next to its anchor */
static void
go_to(
	Fx           *f,
	LfWorldQuest *quest,
	gfloat        east
){
	g_autoptr(GError) error = NULL;
	const LfWorldQuestSpot *spot;
	LfWorld *world;
	gfloat feet[3];
	gint x;
	gint y;

	spot = lf_world_quest_get_spot(quest);
	world = lf_session_get_world(f->session);
	if (!lf_world_get_map_pixel(world, &x, &y) || x != spot->map_x || y != spot->map_y) {
		g_assert_true(lf_world_teleport_map_pixel(world, spot->map_x, spot->map_y, LF_ARRIVAL_ORIGIN, &error));
		g_assert_no_error(error);
		run(f, 6);
	}
	g_assert_true(lf_world_quest_objective_anchor_point(lf_world_quest_get_objective(quest), f->session, east, 0.0f,
	                                                    feet));
	lf_session_teleport_player(f->session, feet);
	run(f, 3);
}

/* kills every living enemy of the active space; returns how many */
static guint
kill_all(Fx *f)
{
	LfEntityManager *entities;
	guint killed;
	guint i;

	entities = lf_session_get_entities(f->session);
	killed = 0;
	for (i = 0; i < lf_entity_manager_get_count(entities); i++) {
		LfEntity *entity;

		entity = lf_entity_manager_get_entity(entities, i);
		if (LF_IS_ENEMY(entity) && !lf_entity_is_dead(entity)) {
			lf_entity_die(entity, player(f));
			killed++;
		}
	}
	return killed;
}

static guint
alive_enemies(Fx *f)
{
	LfEntityManager *entities;
	guint alive;
	guint i;

	entities = lf_session_get_entities(f->session);
	alive = 0;
	for (i = 0; i < lf_entity_manager_get_count(entities); i++) {
		LfEntity *entity;

		entity = lf_entity_manager_get_entity(entities, i);
		if (LF_IS_ENEMY(entity) && !lf_entity_is_dead(entity))
			alive++;
	}
	return alive;
}

static gboolean
click(
	Fx      *f,
	guint64  uid
){
	g_autoptr(GError) error = NULL;
	LfNpc *npc;
	gboolean handled;

	npc = lf_npc_manager_find(lf_session_get_npcs(f->session), LF_WORLD_QUEST_LOAD_ID(uid, 0));
	if (npc == NULL)
		return FALSE;
	handled = lf_npc_manager_click(lf_session_get_npcs(f->session), f->session, npc, LF_ACTIVATION_MODE_TALK,
	                               &error);
	g_assert_no_error(error);
	return handled;
}

static void
assert_completed(
	Fx           *f,
	LfWorldQuest *quest,
	gint          gold_before
){
	g_assert_cmpint(lf_world_quest_get_state(quest), ==, LF_WORLD_QUEST_STATE_COMPLETED);
	g_assert_true(lf_world_quest_objective_is_complete(lf_world_quest_get_objective(quest)));
	g_assert_cmpuint(f->hooks[1], ==, 1);
	g_assert_cmpstr(f->last_rewards, ==, "75 gold");
	g_assert_cmpint(lf_entity_get_gold(player(f)), ==, gold_before + 75);
	g_assert_cmpuint(lf_world_quests_get_completed_total(f->wq), ==, 1);
	g_assert_cmpuint(lf_world_quests_get_emissary_progress(f->wq, 0), ==, 1);
	/* it left the quest log and the tracker */
	g_assert_null(lf_quest_guidance_get_log_item(lf_quest_guidance_get_for_session(f->session),
	                                             lf_world_quest_get_uid(quest)));
	g_assert_false(lf_quest_guidance_is_tracked(lf_quest_guidance_get_for_session(f->session),
	                                            lf_world_quest_get_uid(quest)));
}

/* =========================================================================
 * Each objective kind on the session
 * ========================================================================= */

/* the kill objective's elite, standing */
static LfEntity *
alive_foe(
	Fx           *f,
	LfWorldQuest *quest
){
	LfEntity *foe;

	foe = lf_entity_manager_find(lf_session_get_entities(f->session),
	                             lf_world_quest_kill_get_foe(LF_WORLD_QUEST_KILL(lf_world_quest_get_objective(quest))));
	g_assert_nonnull(foe);
	g_assert_false(lf_entity_is_dead(foe));
	return foe;
}

static void
test_kill_and_guidance(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(LfQuestLogItem) row = NULL;
	g_autoptr(LfQuestWaypoint) w = NULL;
	g_autoptr(GPtrArray) log = NULL;
	g_autoptr(GPtrArray) marks = NULL;
	g_autoptr(GError) error = NULL;
	LfQuestGuidance *guidance;
	LfWorldQuest *quest;
	LfEntity *foe;
	gfloat where[3];
	guint64 uid;
	gint gold;
	guint i;
	gboolean marked;

	(void)data;
	guidance = lf_quest_guidance_get_for_session(f->session);
	g_assert_cmpuint(lf_quest_guidance_get_source_count(guidance), ==, 1);
	quest = only(f, KIND_YAML("t-kill", "kill", "    foes: [0]\n"), FALSE);
	uid = lf_world_quest_get_uid(quest);

	/* on offer: on the maps, not in the log */
	marks = lf_quest_guidance_get_map_marks(guidance);
	marked = FALSE;
	for (i = 0; i < marks->len; i++)
		marked |= ((LfQuestObjective *)g_ptr_array_index(marks, i))->uid == uid;
	g_assert_true(marked);
	g_assert_null(lf_quest_guidance_get_log_item(guidance, uid));

	/* taken up: in the log under its own zone, tracked, not abandonable */
	g_assert_true(lf_world_quests_start(f->wq, uid, &error));
	g_assert_no_error(error);
	g_assert_true(lf_quest_guidance_find_source(guidance, uid) == LF_QUEST_OBJECTIVE_SOURCE(f->wq));
	row = lf_quest_guidance_get_log_item(guidance, uid);
	g_assert_nonnull(row);
	g_assert_cmpstr(row->zone, ==, LF_WORLD_QUESTS_ZONE);
	g_assert_cmpstr(row->title, ==, "Test t-kill");
	g_assert_true(row->tracked);
	g_assert_cmpint(row->deadline, ==, 7200);
	g_assert_cmpuint(row->objectives->len, ==, 1);
	g_assert_cmpstr(((LfQuestObjective *)g_ptr_array_index(row->objectives, 0))->text, ==, "Defeat Testy (0/1)");
	log = lf_quest_guidance_list(guidance, LF_QUEST_LOG_FILTER_TRACKED, LF_QUEST_LOG_SORT_ZONE, "testy");
	g_assert_cmpuint(log->len, ==, 1);
	g_assert_false(lf_quest_guidance_abandon(guidance, uid, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_cmpuint(lf_quest_guidance_get_focus(guidance), ==, uid);

	/* far from the spot: nothing placed yet; the waypoint walks to the spot */
	g_assert_false(lf_world_quest_objective_is_materialized(lf_world_quest_get_objective(quest)));

	/* at the spot: the named elite stands; the waypoint points at it */
	go_to(f, quest, 30.0f);
	g_assert_true(lf_world_quest_objective_is_materialized(lf_world_quest_get_objective(quest)));
	foe = lf_entity_manager_find(lf_session_get_entities(f->session),
	                             lf_world_quest_kill_get_foe(LF_WORLD_QUEST_KILL(lf_world_quest_get_objective(quest))));
	g_assert_nonnull(foe);
	g_assert_cmpstr(lf_entity_get_name(foe), ==, "Testy");
	g_assert_cmpint(lf_enemy_get_rank(LF_ENEMY(foe)), !=, LF_FOE_RANK_PLAIN);
	run(f, 1);
	w = lf_quest_guidance_get_waypoint(guidance, 0);
	g_assert_nonnull(w);
	g_assert_cmpuint(w->uid, ==, uid);
	g_assert_cmpint(w->step, ==, LF_QUEST_WAYPOINT_STEP_TARGET);
	g_assert_true(w->has_target);
	lf_entity_get_position(foe, where);
	g_assert_cmpfloat(fabsf(w->target[0] - where[0]) + fabsf(w->target[2] - where[2]), <, 0.01f);
	g_assert_cmpfloat(w->distance, >, 0.0f);

	/* a save mid-objective comes back with the elite to kill */
	{
		LfSaveGame *save;
		LfWorldQuest *back;

		save = lf_session_get_save_game(f->session);
		g_assert_true(lf_save_game_save(save, "wq", LF_SAVE_KIND_MANUAL, "World quest", &error));
		g_assert_no_error(error);
		g_assert_cmpuint(lf_save_game_get_section_version(save, LF_WORLD_QUESTS_SAVE_SECTION), ==, 2);
		lf_world_quests_reset(f->wq);
		g_assert_null(lf_world_quests_find(f->wq, uid));
		g_assert_true(lf_save_game_load(save, "wq", &error));
		g_assert_no_error(error);
		run(f, 3);
		back = lf_world_quests_find(f->wq, uid);
		g_assert_nonnull(back);
		g_assert_cmpint(lf_world_quest_get_state(back), ==, LF_WORLD_QUEST_STATE_ACTIVE);
		g_assert_true(lf_world_quest_objective_is_materialized(lf_world_quest_get_objective(back)));
		quest = back;
		foe = alive_foe(f, quest);
	}

	gold = lf_entity_get_gold(player(f));
	lf_entity_die(foe, player(f));
	run(f, 2);
	assert_completed(f, quest, gold);
	g_assert_null(lf_quest_guidance_get_waypoint(guidance, uid));
}

static void
test_gather(
	Fx            *f,
	gconstpointer  data
){
	LfWorldQuest *quest;
	LfLootSystem *loot;
	guint64 uid;
	gint gold;
	guint i;

	(void)data;
	quest = only(f, KIND_YAML("t-gather", "gather", "    count: 3\n    item: [15, 0]\n"), TRUE);
	uid = lf_world_quest_get_uid(quest);
	go_to(f, quest, 0.0f);
	loot = lf_session_get_loot(f->session);
	gold = lf_entity_get_gold(player(f));
	for (i = 0; i < 3; i++) {
		LfContainer *node;
		LfItem *item;

		node = lf_loot_system_find(loot, LF_WORLD_QUEST_LOAD_ID(uid, i + 1));
		g_assert_nonnull(node);
		g_assert_cmpuint(lf_item_collection_get_count(lf_container_get_items(node)), ==, 1);
		item = lf_item_collection_get_item(lf_container_get_items(node), 0);
		{
			g_autofree gchar *name = lf_item_get_name(item);

			g_assert_cmpstr(name, ==, "Testy");
		}
		g_assert_false(lf_world_quest_gather_is_collected(LF_WORLD_QUEST_GATHER(lf_world_quest_get_objective(quest)),
		                                                  i));
		lf_loot_system_take(loot, node, item);
		g_assert_true(lf_world_quest_gather_is_collected(LF_WORLD_QUEST_GATHER(lf_world_quest_get_objective(quest)),
		                                                 i));
		g_assert_cmpint(lf_world_quest_objective_get_progress(lf_world_quest_get_objective(quest)), ==, (gint)i + 1);
		run(f, 1);
	}
	g_assert_null(lf_loot_system_find(loot, LF_WORLD_QUEST_LOAD_ID(uid, 4)));
	assert_completed(f, quest, gold);
}

static void
test_rescue(
	Fx            *f,
	gconstpointer  data
){
	LfWorldQuestRescue *rescue;
	LfWorldQuest *quest;
	guint64 uid;
	gint gold;

	(void)data;
	quest = only(f, KIND_YAML("t-rescue", "rescue", "    count: 2\n    foes: [0, 128]\n"), TRUE);
	uid = lf_world_quest_get_uid(quest);
	go_to(f, quest, 3.0f);
	rescue = LF_WORLD_QUEST_RESCUE(lf_world_quest_get_objective(quest));
	g_assert_cmpint(lf_world_quest_rescue_get_guards_left(rescue), ==, 2);
	g_assert_cmpuint(alive_enemies(f), >=, 2);
	/* the captive will not come while the guards stand: the click is taken */
	g_assert_true(click(f, uid));
	run(f, 1);
	g_assert_cmpint(lf_world_quest_get_state(quest), ==, LF_WORLD_QUEST_STATE_ACTIVE);
	gold = lf_entity_get_gold(player(f));
	g_assert_cmpuint(kill_all(f), >=, 2);
	g_assert_cmpint(lf_world_quest_rescue_get_guards_left(rescue), ==, 0);
	g_assert_true(click(f, uid));
	run(f, 1);
	g_assert_null(lf_npc_manager_find(lf_session_get_npcs(f->session), LF_WORLD_QUEST_LOAD_ID(uid, 0)));
	assert_completed(f, quest, gold);
}

/* gaps (G10): worldquests.dungeon-rescues: the captive and the guards held deep in one of the region's dungeons */
static void
test_dungeon_rescue(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfLocation) castle = NULL;
	const LfWorldQuestSpot *spot;
	LfArrivalPoint arrival;
	LfWorldQuest *quest;
	LfWorld *world;
	guint64 uid;
	gint gold;
	guint r;
	guint l;

	(void)data;
	g_object_set(f->world.config, "worldquests-dungeon-rescues", TRUE, NULL);
	quest = only(f, KIND_YAML("t-held", "rescue", "    count: 2\n    foes: [0]\n"), FALSE);
	uid = lf_world_quest_get_uid(quest);
	spot = lf_world_quest_get_spot(quest);
	g_assert_cmpint(spot->map_x, ==, LF_TS_DUNGEON_X);
	g_assert_cmpint(spot->map_y, ==, LF_TS_DUNGEON_Y);
	g_assert_cmpstr(lf_world_quest_get_location_name(quest), ==, LF_TS_DUNGEON_NAME);
	/* outside at its pixel nothing stands, and it is not taken up even
	 * with worldquests.auto-start */
	g_object_set(f->world.config, "worldquests-auto-start", TRUE, NULL);
	world = lf_session_get_world(f->session);
	g_assert_true(lf_world_teleport_map_pixel(world, spot->map_x, spot->map_y, LF_ARRIVAL_ORIGIN, &error));
	g_assert_no_error(error);
	run(f, 6);
	g_assert_cmpint(lf_world_quest_get_state(quest), ==, LF_WORLD_QUEST_STATE_OFFERED);
	g_assert_null(lf_npc_manager_find(lf_session_get_npcs(f->session), LF_WORLD_QUEST_LOAD_ID(uid, 0)));
	/* inside the dungeon: taken up, the captive and the guards deep in it */
	g_assert_true(lf_maps_file_find_location(lf_world_get_maps(world), NULL, LF_TS_DUNGEON_NAME, &r, &l, &error));
	castle = lf_maps_file_get_location(lf_world_get_maps(world), r, l, &error);
	g_assert_no_error(error);
	g_assert_true(lf_world_enter_dungeon(world, castle, FALSE, &error));
	g_assert_no_error(error);
	g_assert_true(lf_world_get_arrival(world, &arrival));
	lf_session_teleport_player(f->session, arrival.position);
	run(f, 3);
	g_assert_cmpint(lf_world_quest_get_state(quest), ==, LF_WORLD_QUEST_STATE_ACTIVE);
	g_assert_nonnull(lf_npc_manager_find(lf_session_get_npcs(f->session), LF_WORLD_QUEST_LOAD_ID(uid, 0)));
	g_assert_cmpuint(alive_enemies(f), >=, 2);
	gold = lf_entity_get_gold(player(f));
	g_assert_cmpuint(kill_all(f), >=, 2);
	g_assert_true(click(f, uid));
	run(f, 1);
	assert_completed(f, quest, gold);
}

static void
test_escort(
	Fx            *f,
	gconstpointer  data
){
	LfWorldQuestEscort *escort;
	LfWorldQuest *quest;
	gboolean ambushed;
	guint64 uid;
	gint gold;
	guint step;

	(void)data;
	quest = only(f, KIND_YAML("t-escort", "escort", "    count: 2\n    foes: [0]\n"), TRUE);
	uid = lf_world_quest_get_uid(quest);
	go_to(f, quest, 2.0f);
	escort = LF_WORLD_QUEST_ESCORT(lf_world_quest_get_objective(quest));
	g_assert_nonnull(lf_npc_manager_find(lf_session_get_npcs(f->session), LF_WORLD_QUEST_LOAD_ID(uid, 0)));
	g_assert_cmpfloat(lf_world_quest_escort_get_fraction(escort), <, 0.01);

	/* left behind, the traveller waits */
	{
		g_autoptr(GError) error = NULL;
		gfloat far[3];

		g_assert_true(lf_world_quest_objective_anchor_point(LF_WORLD_QUEST_OBJECTIVE(escort), f->session, -60.0f,
		                                                    0.0f, far));
		lf_session_teleport_player(f->session, far);
		run(f, 20);
		g_assert_cmpfloat(lf_world_quest_escort_get_fraction(escort), <, 0.01);
	}
	/* walking along: the player keeps beside the traveller; the ambush is fought */
	gold = lf_entity_get_gold(player(f));
	ambushed = FALSE;
	for (step = 0; step < 200 && lf_world_quest_get_state(quest) == LF_WORLD_QUEST_STATE_ACTIVE; step++) {
		LfNpc *npc;
		gfloat where[3];

		npc = lf_npc_manager_find(lf_session_get_npcs(f->session), LF_WORLD_QUEST_LOAD_ID(uid, 0));
		if (npc != NULL) {
			lf_npc_get_position(npc, where);
			where[0] += 1.5f;
			lf_session_teleport_player(f->session, where);
		}
		if (alive_enemies(f) > 0) {
			ambushed = TRUE;
			g_assert_cmpfloat(lf_world_quest_escort_get_fraction(escort), >=, 0.5);
			kill_all(f);
		}
		run(f, 10);
	}
	g_assert_true(ambushed);
	g_assert_cmpfloat(lf_world_quest_escort_get_fraction(escort), ==, 1.0);
	assert_completed(f, quest, gold);
}

/* a road along row 200 from x 100 to 112 (the living tests' network) */
static LfRoadNetwork *
row_roads(LfSession *session)
{
	static const LfRoadNode nodes[] = {
		{ 100, 200, LF_LOCATION_TYPE_TOWN_CITY },
		{ 106, 200, LF_LOCATION_TYPE_TOWN_CITY },
		{ 112, 200, LF_LOCATION_TYPE_TOWN_CITY }
	};
	g_autofree guint8 *heights = NULL;
	g_autofree guint8 *water = NULL;
	g_autoptr(GError) error = NULL;
	LfWoodsFile *woods;
	LfRoadNetwork *net;
	gint x;
	gint y;

	woods = lf_world_get_woods(lf_session_get_world(session));
	g_assert_nonnull(woods);
	heights = g_new(guint8, LF_MAP_PIXEL_WIDTH * LF_MAP_PIXEL_HEIGHT);
	water = g_new0(guint8, LF_MAP_PIXEL_WIDTH * LF_MAP_PIXEL_HEIGHT);
	for (y = 0; y < LF_MAP_PIXEL_HEIGHT; y++)
		for (x = 0; x < LF_MAP_PIXEL_WIDTH; x++)
			heights[y * LF_MAP_PIXEL_WIDTH + x] = lf_woods_file_get_height_value(woods, x, y);
	net = lf_road_network_build(nodes, G_N_ELEMENTS(nodes), heights, water, &error);
	g_assert_no_error(error);
	return net;
}

/*
 * test_escort_road (M13 gaps): an escort follows M10's roads.  The board
 * puts it on a road pixel's centre; the traveller walks one of that
 * pixel's arms, 600 m at the road pace, in a straight line along the
 * road (here row 200: its Z never changes) and not the old north east
 * stretch; the ambush stands ahead on the road.
 */
static void
test_escort_road(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(LfRoadNetwork) net = NULL;
	LfWorldQuestEscort *escort;
	const LfWorldQuestSpot *spot;
	LfWorldQuest *quest;
	LfLiving *living;
	gboolean sampled;
	guint64 uid;
	guint step;
	gint gold;

	(void)data;
	living = lf_living_get_for_session(f->session);
	g_assert_nonnull(living);
	net = row_roads(f->session);
	lf_living_set_roads(living, net);

	quest = only(f, KIND_YAML("t-road", "escort", "    count: 2\n    foes: [0]\n"), TRUE);
	uid = lf_world_quest_get_uid(quest);
	spot = lf_world_quest_get_spot(quest);
	/* on the road, at a pixel's centre */
	g_assert_cmpint(spot->map_y, ==, 200);
	g_assert_cmpint(lf_road_network_get_kind(net, spot->map_x, spot->map_y), ==, LF_ROAD_KIND_ROAD);
	{
		gint cx;
		gint cz;

		lf_map_coords_map_pixel_to_world_coord(spot->map_x, spot->map_y, &cx, &cz);
		g_assert_cmpfloat(spot->world_x, ==, (gdouble)cx + 16384.0);
		g_assert_cmpfloat(spot->world_z, ==, (gdouble)cz + 16384.0);
	}
	go_to(f, quest, 2.0f);
	escort = LF_WORLD_QUEST_ESCORT(lf_world_quest_get_objective(quest));
	run(f, 2);
	g_assert_true(lf_world_quest_escort_get_on_road(escort));
	g_assert_cmpfloat(lf_world_quest_escort_get_length(escort), ==, LF_WORLD_QUEST_ESCORT_ROAD_LENGTH);

	/* walking: beside the traveller, the traveller keeps to the road line (Z of the anchor) */
	gold = lf_entity_get_gold(player(f));
	sampled = FALSE;
	for (step = 0; step < 400 && lf_world_quest_get_state(quest) == LF_WORLD_QUEST_STATE_ACTIVE; step++) {
		LfNpc *npc;
		gfloat where[3];

		npc = lf_npc_manager_find(lf_session_get_npcs(f->session), LF_WORLD_QUEST_LOAD_ID(uid, 0));
		if (npc != NULL) {
			gfloat anchor[3];
			gdouble fraction;

			lf_npc_get_position(npc, where);
			fraction = lf_world_quest_escort_get_fraction(escort);
			if (!sampled && fraction > 0.3 && lf_world_quest_objective_anchor_point(LF_WORLD_QUEST_OBJECTIVE(escort),
			                                                                       f->session, 0.0f, 0.0f, anchor)) {
				/* along the road: the Z is the anchor's, the X has gone fraction x 600 m east or west */
				g_assert_cmpfloat(fabsf(where[2] - anchor[2]), <, 1.0f);
				g_assert_cmpfloat(fabs(fabsf(where[0] - anchor[0]) - fraction * LF_WORLD_QUEST_ESCORT_ROAD_LENGTH), <,
				                  4.0);
				sampled = TRUE;
			}
			where[0] += 1.5f;
			lf_session_teleport_player(f->session, where);
		}
		if (alive_enemies(f) > 0)
			kill_all(f);
		run(f, 10);
	}
	g_assert_true(sampled);
	g_assert_cmpfloat(lf_world_quest_escort_get_fraction(escort), ==, 1.0);
	assert_completed(f, quest, gold);
	lf_living_set_roads(living, NULL);
}

static void
test_deliver(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(LfItem) parcel = NULL;
	LfItemCollection *items;
	LfWorldQuest *quest;
	guint64 uid;
	guint64 parcel_uid;
	gint gold;

	(void)data;
	quest = only(f, KIND_YAML("t-deliver", "deliver", "    item: [27, 8]\n"), TRUE);
	uid = lf_world_quest_get_uid(quest);
	g_assert_cmpint(lf_world_quest_get_spot(quest)->location, ==, 0);
	g_assert_cmpstr(lf_world_quest_get_location_name(quest), ==, "Sentinel Docks");
	/* taking it up handed over the parcel */
	parcel_uid = lf_world_quest_deliver_get_parcel(LF_WORLD_QUEST_DELIVER(lf_world_quest_get_objective(quest)));
	g_assert_cmpuint(parcel_uid, !=, 0);
	items = lf_entity_get_items(player(f));
	parcel = g_object_ref(lf_item_collection_find(items, parcel_uid));
	{
		g_autofree gchar *name = lf_item_get_name(parcel);

		g_assert_cmpstr(name, ==, "Parcel for Testy");
	}
	go_to(f, quest, 2.0f);

	/* without the parcel the recipient waits */
	g_assert_true(lf_item_collection_remove(items, parcel));
	g_assert_true(click(f, uid));
	run(f, 1);
	g_assert_cmpint(lf_world_quest_get_state(quest), ==, LF_WORLD_QUEST_STATE_ACTIVE);
	lf_item_collection_add(items, parcel);
	gold = lf_entity_get_gold(player(f));
	g_assert_true(click(f, uid));
	run(f, 1);
	g_assert_null(lf_item_collection_find(items, parcel_uid));
	assert_completed(f, quest, gold);
}

static void
test_clear_camp(
	Fx            *f,
	gconstpointer  data
){
	LfWorldQuest *quest;
	gint gold;

	(void)data;
	quest = only(f, KIND_YAML("t-camp", "clear-camp", "    count: 3\n    foes: [0, 0, 128]\n"), TRUE);
	go_to(f, quest, 0.0f);
	g_assert_cmpuint(alive_enemies(f), >=, 3);
	gold = lf_entity_get_gold(player(f));
	g_assert_cmpuint(kill_all(f), >=, 3);
	g_assert_cmpint(lf_world_quest_objective_get_progress(lf_world_quest_get_objective(quest)), ==, 3);
	run(f, 1);
	assert_completed(f, quest, gold);
}

static void
test_defend(
	Fx            *f,
	gconstpointer  data
){
	LfWorldQuestDefend *defend;
	LfWorldQuest *quest;
	gint gold;
	guint wave;

	(void)data;
	quest = only(f, KIND_YAML("t-defend", "defend", "    count: 2\n    foes: [0]\n"), TRUE);
	g_assert_cmpint(lf_world_quest_get_spot(quest)->location, ==, 0);
	go_to(f, quest, 0.0f);
	defend = LF_WORLD_QUEST_DEFEND(lf_world_quest_get_objective(quest));
	gold = lf_entity_get_gold(player(f));
	for (wave = 0; wave < 2; wave++) {
		/* the wave stands: two foes, then three */
		g_assert_cmpuint(lf_world_quest_defend_get_wave_alive(defend), ==, 2 + wave);
		g_assert_cmpuint(kill_all(f), ==, 2 + wave);
		run(f, 2);
		g_assert_cmpint(lf_world_quest_objective_get_progress(LF_WORLD_QUEST_OBJECTIVE(defend)), ==, (gint)wave + 1);
		/* the pause before the next wave */
		if (wave == 0) {
			g_assert_cmpuint(lf_world_quest_defend_get_wave_alive(defend), ==, 0);
			run(f, (guint)(LF_WORLD_QUEST_DEFEND_PAUSE / 0.1) + 2);
		}
	}
	assert_completed(f, quest, gold);
}

/* an active quest left to run out: the expired hook, gone from the log */
static void
test_session_expiry(
	Fx            *f,
	gconstpointer  data
){
	LfWorldQuest *quest;
	LfWorldTime *clock;
	guint64 uid;

	(void)data;
	quest = only(f, KIND_YAML("t-late", "kill", "    foes: [0]\n"), TRUE);
	uid = lf_world_quest_get_uid(quest);
	go_to(f, quest, 0.0f);
	g_assert_cmpuint(alive_enemies(f), ==, 1);
	clock = lf_session_get_world_time(f->session);
	lf_world_time_raise_time(clock, 3 * 3600);
	run(f, 2);
	g_assert_cmpuint(f->hooks[2], ==, 1);
	g_assert_null(lf_world_quests_find(f->wq, uid));
	/* what it placed is gone, and the slot holds the next quest */
	g_assert_cmpuint(alive_enemies(f), ==, 0);
	g_assert_null(lf_quest_guidance_get_log_item(lf_quest_guidance_get_for_session(f->session), uid));
	{
		g_autoptr(GPtrArray) board = lf_world_quests_get_board(f->wq, 0);

		g_assert_cmpuint(board->len, ==, 1);
		g_assert_cmpuint(lf_world_quest_get_spot((LfWorldQuest *)g_ptr_array_index(board, 0))->generation, >=, 1);
	}
}

/* the session's rewards: gold, a gear piece of the tier, reputation,
 * materials, a mount, an achievement; the emissary's bonus */
static void
test_session_rewards(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_auto(GStrv) mounts = NULL;
	LfAchievements *achievements;
	LfItemCollection *items;
	LfWorldQuest *quest;
	LfGear *gear;
	guint before;
	guint i;
	gboolean tiered;

	(void)data;
	g_object_set(f->world.config, "loot-tiers", TRUE, "worldquests-emissary-count", 1, NULL);
	quest = only(f,
		"version: 1\n"
		"templates:\n"
		"  - id: t-rich\n"
		"    kind: kill\n"
		"    title: Rich\n"
		"    regions: [0]\n"
		"    rewards:\n"
		"      - { kind: gold, amount: 10 }\n"
		"      - { kind: gear, tier: rare }\n"
		"      - { kind: reputation, amount: 4 }\n"
		"      - { kind: materials, id: iron-ore, amount: 3 }\n"
		"      - { kind: mount, id: ash-courser }\n"
		"      - { kind: achievement, id: warden-of-the-roads }\n"
		"      - { kind: gold, amount: 1000, chance: 0 }\n", TRUE);
	items = lf_entity_get_items(player(f));
	before = lf_item_collection_get_count(items);
	gear = lf_gear_get_for_session(f->session);
	g_assert_true(lf_world_quests_complete(f->wq, lf_world_quest_get_uid(quest), &error));
	g_assert_no_error(error);
	/* a rare piece from the quest, another from the emissary */
	g_assert_cmpuint(lf_item_collection_get_count(items), ==, before + 2);
	tiered = FALSE;
	for (i = before; i < lf_item_collection_get_count(items); i++)
		tiered |= lf_item_get_tier(lf_item_collection_get_item(items, i)) == LF_ITEM_TIER_RARE;
	g_assert_true(tiered);
	g_assert_cmpint(lf_gear_get_material(gear, "iron-ore"), ==, 3);
	mounts = lf_world_quests_get_mounts(f->wq);
	g_assert_cmpstr(mounts[0], ==, "ash-courser");

	achievements = lf_achievements_get_for_session(f->session);
	g_assert_nonnull(lf_achievements_get(achievements, "warden-of-the-roads"));
	g_assert_true(lrg_achievement_is_unlocked(LRG_ACHIEVEMENT(lf_achievements_get(achievements,
	                                                                              "warden-of-the-roads"))));
	/* the zero-chance gold was not paid; the emissary was */
	g_assert_null(strstr(f->last_rewards, "1000"));
	g_assert_nonnull(strstr(f->last_rewards, "10 gold"));
	g_assert_true(f->last_emissary);
	g_assert_true(lf_world_quests_is_emissary_paid(f->wq, 0));
	/* the world quest achievements count the hook */
	run(f, 1);
	g_assert_true(lrg_achievement_is_unlocked(LRG_ACHIEVEMENT(lf_achievements_get(achievements, "first-world-quest"))));
	g_assert_true(lrg_achievement_is_unlocked(LRG_ACHIEVEMENT(lf_achievements_get(achievements, "emissary-favour"))));

	/* --- the mount is a real horse (M13 gaps): the steeds are off, it waits;
	 * on, it joins the stable as a rare horse with the bond of an old friend --- */
	{
		g_auto(GStrv) pending = NULL;
		g_autoptr(LfSteed) horse = NULL;
		LfSteeds *steeds;
		guint id;
		guint k;

		steeds = lf_steeds_get_for_session(f->session);
		g_assert_nonnull(steeds);
		pending = lf_world_quests_get_pending_mounts(f->wq);
		g_assert_cmpuint(g_strv_length(pending), ==, 1);
		g_assert_cmpstr(pending[0], ==, "ash-courser");
		g_assert_cmpuint(lf_steeds_get_count(steeds, LF_STEED_KIND_HORSE), ==, 0);
		g_assert_cmpuint(lf_world_quests_grant_mounts(f->wq), ==, 0);
		g_object_set(f->world.config, "steeds-enabled", TRUE, NULL);
		run(f, 2);
		g_assert_cmpuint(lf_steeds_get_count(steeds, LF_STEED_KIND_HORSE), ==, 1);
		id = lf_steeds_get_active(steeds, LF_STEED_KIND_HORSE);
		g_assert_cmpuint(id, !=, 0);
		horse = lf_steeds_get(steeds, id);
		g_assert_cmpstr(horse->name, ==, "Ash Courser");
		g_assert_cmpint(horse->coat, ==, LF_HORSE_COAT_GREY);
		g_assert_cmpfloat(horse->bond, ==, 100.0);
		g_assert_cmpfloat(lf_steed_get_speed_factor(horse), >, 1.0);
		g_clear_pointer(&pending, g_strfreev);
		pending = lf_world_quests_get_pending_mounts(f->wq);
		g_assert_cmpuint(g_strv_length(pending), ==, 0);
		/* it is still in the record of mounts won, and not given twice */
		g_assert_cmpuint(lf_world_quests_grant_mounts(f->wq), ==, 0);
		g_assert_cmpuint(lf_steeds_get_count(steeds, LF_STEED_KIND_HORSE), ==, 1);

		/* --- a full stable keeps the next mount pending, until a stall is free --- */
		for (k = 1; k < LF_STEEDS_MAX; k++) {
			g_autoptr(LfSteed) filler = NULL;
			g_autofree gchar *filler_name = NULL;

			filler_name = g_strdup_printf("Mule %u", k);
			filler = lf_steed_new_horse(filler_name, LF_HORSE_COAT_BAY);
			g_assert_cmpuint(lf_steeds_add(steeds, filler, NULL), !=, 0);
		}
		f->hooks[0] = 0;
		f->hooks[1] = 0;
		quest = only(f,
			"version: 1\n"
			"templates:\n"
			"  - { id: t-mount, kind: kill, title: Mount, regions: [0], rewards: [ { kind: mount, id: night-palfrey } ] }\n",
			TRUE);
		g_assert_true(lf_world_quests_complete(f->wq, lf_world_quest_get_uid(quest), &error));
		g_assert_no_error(error);
		g_clear_pointer(&pending, g_strfreev);
		pending = lf_world_quests_get_pending_mounts(f->wq);
		g_assert_cmpuint(g_strv_length(pending), ==, 1);
		g_assert_cmpstr(pending[0], ==, "night-palfrey");
		g_assert_cmpuint(lf_steeds_get_count(steeds, LF_STEED_KIND_HORSE), ==, LF_STEEDS_MAX);
		run(f, 2);
		g_clear_pointer(&pending, g_strfreev);
		pending = lf_world_quests_get_pending_mounts(f->wq);
		g_assert_cmpuint(g_strv_length(pending), ==, 1);

		/* the pending mount is saved: a stall frees up after a save and a load */
		{
			LfSaveGame *save;

			save = lf_session_get_save_game(f->session);
			g_assert_true(lf_save_game_save(save, "mount", LF_SAVE_KIND_MANUAL, "mount", &error));
			g_assert_no_error(error);
			lf_world_quests_reset(f->wq);
			g_assert_true(lf_save_game_load(save, "mount", &error));
			g_assert_no_error(error);
			g_clear_pointer(&pending, g_strfreev);
			pending = lf_world_quests_get_pending_mounts(f->wq);
			g_assert_cmpuint(g_strv_length(pending), ==, 1);
			g_assert_cmpstr(pending[0], ==, "night-palfrey");
		}
		{
			g_autoptr(GPtrArray) stable = NULL;

			stable = lf_steeds_list(steeds);
			g_assert_true(lf_steeds_remove(steeds, ((LfSteed *)g_ptr_array_index(stable, stable->len - 1))->id,
			                               NULL));
		}
		run(f, 2);
		g_clear_pointer(&pending, g_strfreev);
		pending = lf_world_quests_get_pending_mounts(f->wq);
		g_assert_cmpuint(g_strv_length(pending), ==, 0);
		g_assert_cmpuint(lf_steeds_get_count(steeds, LF_STEED_KIND_HORSE), ==, LF_STEEDS_MAX);
	}
}

/* off: no board rolls, nothing is placed */
static void
test_session_off(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GArray) regions = NULL;

	(void)data;
	g_object_set(f->world.config, "worldquests-enabled", FALSE, NULL);
	lf_world_quests_reset(f->wq);
	run(f, 5);
	regions = lf_world_quests_get_regions(f->wq);
	g_assert_cmpuint(regions->len, ==, 0);
	g_assert_cmpuint(f->hooks[0], ==, 0);
}

/* auto-start: an offer is taken up when the player comes to it */
static void
test_session_auto_start(
	Fx            *f,
	gconstpointer  data
){
	LfWorldQuest *quest;

	(void)data;
	g_object_set(f->world.config, "worldquests-auto-start", TRUE, NULL);
	quest = only(f, KIND_YAML("t-auto", "clear-camp", "    count: 2\n    foes: [0]\n"), FALSE);
	go_to(f, quest, 5.0f);
	run(f, 2);
	g_assert_cmpint(lf_world_quest_get_state(quest), ==, LF_WORLD_QUEST_STATE_ACTIVE);
	g_assert_cmpuint(f->hooks[0], ==, 1);
	g_assert_cmpuint(alive_enemies(f), >=, 2);
}

/* the board window */
static void
test_window(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(LfUiManager) ui = NULL;
	g_autoptr(GError) error = NULL;
	LfWorldQuest *quest;

	(void)data;
	quest = only(f, KIND_YAML("t-board", "kill", "    foes: [0]\n"), FALSE);
	ui = lf_ui_manager_new(f->world.config, f->world.hooks);
	g_assert_true(lf_ui_windows_install(ui, f->session, &error));
	g_assert_no_error(error);
	lf_ui_manager_layout(ui, 320, 200);
	g_assert_null(lf_ui_world_quests_get_line(ui, 0));
	g_assert_true(lf_ui_windows_handle_action(ui, "world-quests"));
	g_assert_true(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_WORLD_QUESTS));
	g_assert_nonnull(lf_ui_manager_get_frame(ui, LF_UI_WORLD_QUESTS_WINDOW_NAME));
	g_assert_nonnull(strstr(lf_ui_world_quests_get_line(ui, 0), "Test t-board"));
	g_assert_null(lf_ui_world_quests_get_line(ui, 1));
	g_assert_nonnull(strstr(lf_ui_world_quests_get_details(ui), "Defeat Testy"));
	g_assert_nonnull(strstr(lf_ui_world_quests_get_details(ui), "75 gold"));
	g_assert_true(lf_ui_world_quests_select(ui, 0));
	g_assert_false(lf_ui_world_quests_select(ui, 1));
	/* Take: under way and the waypoint's focus */
	g_assert_true(lf_ui_world_quests_click(ui, "Take"));
	g_assert_cmpint(lf_world_quest_get_state(quest), ==, LF_WORLD_QUEST_STATE_ACTIVE);
	g_assert_cmpuint(lf_quest_guidance_get_focus(lf_quest_guidance_get_for_session(f->session)), ==,
	                 lf_world_quest_get_uid(quest));
	g_assert_nonnull(strstr(lf_ui_world_quests_get_line(ui, 0), "*"));
	g_assert_false(lf_ui_world_quests_click(ui, "Dance"));
	g_assert_true(lf_ui_world_quests_click(ui, "Close"));
	g_assert_false(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_WORLD_QUESTS));
	/* off: the board does not open */
	g_object_set(f->world.config, "worldquests-enabled", FALSE, NULL);
	g_assert_false(lf_ui_world_quests_open(ui));
}

/* lf.worldquests from Lua */
static void
test_script(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(LfModHost) host = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *dir = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *owner = NULL;
	GValue value = G_VALUE_INIT;
	LrgScripting *scripting;
	static const gchar source[] =
		"assert(lf.worldquests.enabled())\n"
		"local n = lf.worldquests.add_templates([[\n"
		"version: 1\n"
		"templates:\n"
		"  - { id: lua-camp, kind: clear-camp, title: Lua Camp, regions: [0], count: 2, foes: [0],\n"
		"      rewards: [ { kind: gold, amount: 9 } ] }\n"
		"]])\n"
		"assert(n == 1)\n"
		"assert(not pcall(lf.worldquests.add_templates, 'version: 1\\ntemplates: [ { id: lua-camp, kind: kill, title: X } ]'))\n"
		"assert(string.find(lf.worldquests.templates(), 'lua-camp', 1, true))\n"
		"local board = lf.worldquests.board(0)\n"
		"assert(board ~= '')\n"
		"local uid = string.match(board, '^(%d+)')\n"
		"assert(lf.worldquests.info(uid, 'template') == 'lua-camp')\n"
		"assert(lf.worldquests.info(uid, 'kind') == 'clear-camp')\n"
		"assert(lf.worldquests.info(uid, 'state') == 'offered')\n"
		"assert(lf.worldquests.info(uid, 'region') == 0)\n"
		"assert(lf.worldquests.info(uid, 'total') == 2)\n"
		"assert(lf.worldquests.info(uid, 'rewards') == '9 gold')\n"
		"assert(lf.worldquests.info(uid, 'time-left') > 0)\n"
		"assert(not pcall(lf.worldquests.info, uid, 'colour'))\n"
		"assert(not pcall(lf.worldquests.info, '12345', 'title'))\n"
		"assert(lf.worldquests.start(uid))\n"
		"assert(not pcall(lf.worldquests.start, uid))\n"
		"assert(lf.worldquests.active() == uid)\n"
		"assert(lf.worldquests.complete(uid))\n"
		"assert(lf.worldquests.info(uid, 'state') == 'completed')\n"
		"assert(lf.worldquests.completed() == 1)\n"
		"assert(lf.worldquests.emissary(0) == 1)\n"
		"assert(not lf.worldquests.emissary_paid(0))\n"
		"assert(lf.worldquests.mounts() == '')\n"
		"assert(lf.worldquests.regions() == '0')\n"
		"assert(lf.worldquests.update() == 0)\n"
		"assert(lf.worldquests.remove_templates() == 1)\n"
		"assert(not pcall(lf.worldquests.board, -1))\n"
		"ok = true\n";

	(void)data;
	if (!lrg_scripting_manager_is_available(lrg_scripting_manager_get_default(), LRG_SCRIPT_LANGUAGE_LUA)) {
		g_test_skip("no Lua backend in the linked libregnum");
		return;
	}
	lf_world_quests_remove_owner(f->wq, LF_WORLD_QUESTS_BUILTIN_OWNER);
	lf_world_quests_reset(f->wq);
	dir = g_build_filename(g_get_user_data_dir(), "scripts", NULL);
	g_assert_cmpint(g_mkdir_with_parents(dir, 0700), ==, 0);
	path = g_build_filename(dir, "worldquests.lua", NULL);
	g_assert_true(g_file_set_contents(path, source, -1, &error));
	host = lf_mod_host_new(f->world.config, f->world.hooks, NULL);
	lf_mod_host_set_session(host, f->session);
	owner = lf_mod_host_load_script_file(host, path, &error);
	g_assert_no_error(error);
	g_assert_nonnull(owner);
	scripting = LRG_SCRIPTING(lf_mod_host_get_scripting(host, owner));
	g_assert_true(lrg_scripting_get_global(scripting, "ok", &value, &error));
	g_assert_true(g_value_get_boolean(&value));
	g_value_unset(&value);
}

/*
 * Autoplay fast-travels to a world quest's spot, but not when the trip
 * outlasts the quest: then it stops where it stands, the gold and the
 * hours kept (@data non-NULL: the quest that lasts long enough).
 */
static void
test_autoplay_trip(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	const LfWorldQuestSpot *spot;
	LfTravelOptions options;
	LfTravelPlan plan;
	LfWorldTime *clock;
	LfAutoplay *autoplay;
	LfWorldQuest *quest;
	LfWorld *world;
	guint64 before;
	guint64 trip;
	gint gold;
	gint from;
	gint x;
	gint y;
	guint i;

	quest = only(f, data != NULL ? LONG_KILL_YAML : KIND_YAML("kill", "kill", "    foes: [0]\n"), TRUE);
	spot = lf_world_quest_get_spot(quest);
	world = lf_session_get_world(f->session);
	from = spot->map_x >= 60 ? spot->map_x - 40 : spot->map_x + 40;
	g_assert_true(lf_world_teleport_map_pixel(world, from, spot->map_y, LF_ARRIVAL_ORIGIN, &error));
	g_assert_no_error(error);
	run(f, 6);
	lf_entity_set_gold(player(f), 100000);
	g_assert_true(lf_quest_guidance_set_focus(lf_quest_guidance_get_for_session(f->session),
	                                          lf_world_quest_get_uid(quest)));

	/* the measured trip counts the wait for the morning */
	clock = lf_session_get_world_time(f->session);
	lf_travel_options_init(&options);
	g_assert_true(lf_travel_plan(lf_travel_get_for_session(f->session), f->session, spot->map_x, spot->map_y,
	                             &options, &plan, &error));
	g_assert_no_error(error);
	before = lf_world_time_to_seconds(clock);
	trip = lf_travel_get_trip_seconds(f->session, &plan);
	g_assert_cmpuint(trip, >=, (guint64)plan.minutes * 60);
	g_assert_cmpuint(trip, >, 2 * 3600);
	g_assert_cmpuint(lf_world_time_to_seconds(clock), ==, before);

	gold = lf_entity_get_gold(player(f));
	autoplay = lf_autoplay_ensure_for_session(f->session);
	g_assert_true(lf_autoplay_start(autoplay, "quest", NULL, &error));
	g_assert_no_error(error);
	for (i = 0; i < 100 && lf_autoplay_is_running(autoplay); i++) {
		run(f, 1);
		g_assert_true(lf_world_get_map_pixel(world, &x, &y));
		if (x == spot->map_x && y == spot->map_y)
			break;
	}
	g_assert_true(lf_world_get_map_pixel(world, &x, &y));
	g_assert_cmpuint(f->hooks[2], ==, 0);
	if (data != NULL) {
		g_assert_cmpint(x, ==, spot->map_x);
		g_assert_cmpint(y, ==, spot->map_y);
		g_assert_cmpuint(lf_world_time_to_seconds(clock) - before, >=, trip);
		lf_autoplay_stop(autoplay, NULL);
		return;
	}
	g_assert_false(lf_autoplay_is_running(autoplay));
	g_assert_true(g_str_has_prefix(lf_autoplay_get_reason(autoplay), "failed: travel: Test kill ends in "));
	g_assert_cmpint(x, ==, from);
	g_assert_cmpint(lf_entity_get_gold(player(f)), ==, gold);
	g_assert_cmpuint(lf_world_time_to_seconds(clock) - before, <, 3600);
	g_assert_cmpint(lf_world_quest_get_state(quest), ==, LF_WORLD_QUEST_STATE_ACTIVE);
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/world-quests/templates/builtin", test_templates_builtin);
	g_test_add_func("/world-quests/templates/parse", test_templates_parse);
	g_test_add_func("/world-quests/templates/mods", test_templates_mods);
	g_test_add_func("/world-quests/rolling/deterministic", test_rolling_deterministic);
	g_test_add_func("/world-quests/rolling/config", test_rolling_config);
	g_test_add_func("/world-quests/expiry", test_expiry);
	g_test_add_func("/world-quests/emissary", test_emissary);
	g_test_add_func("/world-quests/save-state", test_save_state);

#define ADD(path, func) g_test_add(path, Fx, NULL, fx_setup, func, fx_teardown)
	ADD("/world-quests/session/kill-guidance-save", test_kill_and_guidance);
	ADD("/world-quests/session/gather", test_gather);
	ADD("/world-quests/session/rescue", test_rescue);
	ADD("/world-quests/session/dungeon-rescue", test_dungeon_rescue);
	ADD("/world-quests/session/escort", test_escort);
	ADD("/world-quests/session/escort-road", test_escort_road);
	ADD("/world-quests/session/deliver", test_deliver);
	ADD("/world-quests/session/clear-camp", test_clear_camp);
	ADD("/world-quests/session/defend", test_defend);
	ADD("/world-quests/session/expiry", test_session_expiry);
	ADD("/world-quests/session/rewards", test_session_rewards);
	ADD("/world-quests/session/autoplay-outlasted", test_autoplay_trip);
	g_test_add("/world-quests/session/autoplay-trip", Fx, "long", fx_setup, test_autoplay_trip, fx_teardown);
	ADD("/world-quests/session/off", test_session_off);
	ADD("/world-quests/session/auto-start", test_session_auto_start);
	ADD("/world-quests/session/window", test_window);
	ADD("/world-quests/session/script", test_script);
#undef ADD

	return g_test_run();
}
