/*
 * test-certify.c - the certification harness (M7, unit U7.2)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * lf_quest_certify_goto(), _meet(), _defeat(), _take() and _describe()
 * on a session of the synthetic town and dungeon (the M6 quest fixture
 * with fake quest sites) running TQCERT (tests/fixtures/lf-test-m7.c,
 * U7.2 block): the player is taken to a building of the town and to the
 * remote dungeon by fast travel and the doors, clicks the quest's
 * person, kills its foe through the damage path, takes its item from
 * its container, and the quest answers through its own conditions; the
 * errors of every action; the description of a run; the recorder's log
 * of the play-through; and the lf.test helpers from a Lua script.
 * Everything is invented data.
 */

#include <librefall.h>
#include <libregnum.h>
#include <math.h>
#include <string.h>

#include "fixtures/lf-test-data.h"
#include "fixtures/lf-test-m3.h"
#include "fixtures/lf-test-m6.h"
#include "fixtures/lf-test-m7.h"
#include "fixtures/lf-test-maps.h"
#include "fixtures/lf-test-session.h"
#include "fixtures/lf-test-world.h"
#include "quest/lf-quest-session-world-private.h"

/* the spaces world's town blocks: building 1 has the interior */
#define TAVERN (1)

/* ------------------------------------------------------------------ */
/* the session fixture (as tests/test-m6-quests.c)                     */
/* ------------------------------------------------------------------ */

typedef struct {
	LfTsWorld            world;
	gchar               *dfu;
	gchar               *saves;
	LfSession           *session;
	LfQuestMachine      *machine;
	LfQuestSessionWorld *qworld;
	LfQuestRecorder     *recorder;
} Fx;

/* copies the summer archives as the winter ones (a new game is winter) */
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

/* a site building with one spawn and one item marker inside */
static LfQuestSiteBuilding *
site(
	guint bx,
	guint record,
	gint  type
){
	LfQuestSiteBuilding *b;
	LfQuestMarker marker;

	b = lf_quest_site_building_new(bx, 0, record, type);
	b->quality = 10;
	marker.position[0] = 2.0f;
	marker.position[1] = 0.0f;
	marker.position[2] = -3.0f;
	g_array_append_val(b->spawn_markers, marker);
	marker.position[0] = 4.0f;
	g_array_append_val(b->item_markers, marker);
	return b;
}

/* the town's three blocks: a tavern, a guild hall, a house (building 1 each) */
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
	g_ptr_array_add(out, site(0, TAVERN, LF_BUILDING_TYPE_TAVERN));
	g_ptr_array_add(out, site(1, TAVERN, LF_BUILDING_TYPE_GUILD_HALL));
	g_ptr_array_add(out, site(2, TAVERN, LF_BUILDING_TYPE_HOUSE1));
	return out;
}

/* the dungeon: two spawn markers and one item marker */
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
	lf_tm7_write_certify_pack(f->dfu);
	f->saves = g_build_filename(f->world.root, "saves", NULL);
	g_object_set(f->world.config, "start-cell-x", LF_TS_TOWN_X, "start-cell-y", LF_TS_TOWN_Y,
	             "start-in-dungeon", FALSE, "debug-seed", 7, "debug-fixed-dt", 1.0 / 60.0,
	             "saves-dir", f->saves, "quests-source", "dfu", "quests-dfu-path", f->dfu,
	             NULL);

	f->session = lf_ts_world_new_session(&f->world);
	f->machine = lf_session_get_quest_machine(f->session);
	f->qworld = lf_session_get_quest_world(f->session);
	g_assert_nonnull(f->machine);
	g_assert_nonnull(f->qworld);
	lf_quest_session_world_set_sites_funcs(f->qworld, fake_buildings, fake_dungeon, NULL);
	f->recorder = lf_quest_recorder_new(lf_session_get_hooks(f->session));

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
	g_clear_object(&f->recorder);
	g_clear_object(&f->session);
	g_clear_pointer(&f->dfu, g_free);
	g_clear_pointer(&f->saves, g_free);
	lf_ts_world_teardown(&f->world);
}

/* runs the session for @frames ticks (quests tick at 10 Hz of 60) */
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
start_cert(Fx *f)
{
	g_autoptr(GError) error = NULL;
	guint64 uid;

	uid = lf_quest_machine_start_quest_by_name(f->machine, LF_TM7_CERT_QUEST, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(uid, >, 0);
	run(f, 12);
	return uid;
}

static gboolean
task(
	Fx          *f,
	guint64      uid,
	const gchar *name
){
	return lf_quest_machine_is_task_set(f->machine, uid, name);
}

static LfWorld *
world(Fx *f)
{
	return lf_session_get_world(f->session);
}

/* ------------------------------------------------------------------ */
/* the play-through                                                    */
/* ------------------------------------------------------------------ */

/*
 * TQCERT start to end through the actions only: meet the innkeeper in
 * the tavern, go to the ruin (fast travel and the dungeon's door), kill
 * the rat, take the gem, meet the innkeeper again (travel back, the
 * tavern's door): every task is set by the quest's own condition.
 */
static void
test_play_through(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autofree gchar *log = NULL;
	g_autofree gchar *text = NULL;
	const LfQuestBinding *inn;
	const LfQuestBinding *ruin;
	LfContainer *container;
	LfNpc *gate;
	LfQuest *quest;
	guint64 uid;
	guint64 seconds;
	gfloat feet[3];
	gfloat npc_feet[3];
	gboolean success;
	gint x;
	gint y;
	gint gem;

	(void)data;
	uid = start_cert(f);
	quest = lf_quest_machine_get_quest(f->machine, uid);
	gem = lf_quest_find_resource(quest, "gem");
	inn = lf_quest_machine_get_binding(f->machine, uid, "inn");
	ruin = lf_quest_machine_get_binding(f->machine, uid, "ruin");
	g_assert_cmpint(inn->site_kind, ==, LF_QUEST_SITE_BUILDING);
	g_assert_cmpint(ruin->site_kind, ==, LF_QUEST_SITE_DUNGEON);

	/* --- meet the innkeeper: into the tavern of this town, no travel --- */
	seconds = lf_world_time_to_seconds(lf_session_get_world_time(f->session));
	g_assert_true(lf_quest_certify_meet(f->session, uid, "gate", &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_world_get_space(world(f)), ==, LF_SPACE_INTERIOR);
	g_assert_true(lf_quest_world_is_player_at(LF_QUEST_WORLD(f->qworld), inn));
	g_assert_cmpuint(lf_world_time_to_seconds(lf_session_get_world_time(f->session)), <,
	                 seconds + 60);
	/* standing in front of the innkeeper, within reach */
	gate = lf_quest_session_world_get_person(f->qworld, uid,
	                                         (guint)lf_quest_find_resource(quest, "gate"));
	g_assert_nonnull(gate);
	lf_npc_get_position(gate, npc_feet);
	lf_session_get_player_position(f->session, feet);
	g_assert_cmpfloat(hypotf(feet[0] - npc_feet[0], feet[2] - npc_feet[2]), <, 2.0f);
	run(f, 12);
	g_assert_true(task(f, uid, "met"));
	g_assert_false(task(f, uid, "done"));
	g_assert_false(task(f, uid, "there"));

	/* --- go to the ruin: fast travel to the dungeon, in at its door --- */
	seconds = lf_world_time_to_seconds(lf_session_get_world_time(f->session));
	g_assert_true(lf_quest_certify_goto(f->session, uid, "ruin", &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_world_get_space(world(f)), ==, LF_SPACE_DUNGEON);
	g_assert_true(lf_world_get_map_pixel(world(f), &x, &y));
	g_assert_cmpint(x, ==, LF_TS_DUNGEON_X);
	g_assert_cmpint(y, ==, LF_TS_DUNGEON_Y);
	g_assert_cmpstr(lf_location_get_name(lf_world_get_location(world(f))), ==, LF_TS_DUNGEON_NAME);
	/* the trip took game time */
	g_assert_cmpuint(lf_world_time_to_seconds(lf_session_get_world_time(f->session)), >, seconds);
	/* next to the gem's container at the item marker (x 5) */
	lf_session_get_player_position(f->session, feet);
	g_assert_cmpfloat(fabsf(feet[0] - 5.0f), <, 2.0f);
	run(f, 12);
	g_assert_true(task(f, uid, "there"));

	/* --- kill the rat through the damage path --- */
	g_assert_cmpint(lf_quest_machine_get_foe_kills(f->machine, uid, "ghoul"), ==, 0);
	g_assert_true(lf_quest_certify_defeat(f->session, uid, "ghoul", &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_quest_machine_get_foe_kills(f->machine, uid, "ghoul"), ==, 1);
	run(f, 12);
	g_assert_true(task(f, uid, "slain"));
	/* a dead foe stays defeated */
	g_assert_true(lf_quest_certify_defeat(f->session, uid, "ghoul", &error));
	g_assert_no_error(error);

	/* --- take the gem as the loot window does --- */
	g_assert_false(lf_quest_world_player_has_item(LF_QUEST_WORLD(f->qworld), quest, uid, (guint)gem));
	g_assert_true(lf_quest_certify_take(f->session, uid, "gem", &error));
	g_assert_no_error(error);
	g_assert_true(lf_quest_world_player_has_item(LF_QUEST_WORLD(f->qworld), quest, uid, (guint)gem));
	container = lf_loot_system_find(lf_session_get_loot(f->session),
	                                LF_QUEST_ITEM_LOAD_ID(uid, (guint)gem));
	g_assert_true(container == NULL ||
	              lf_item_collection_get_count(lf_container_get_items(container)) == 0);
	/* carried: taking again succeeds without a container */
	g_assert_true(lf_quest_certify_take(f->session, uid, "gem", &error));
	g_assert_no_error(error);

	/* the description shows the progress */
	text = lf_quest_certify_describe(f->session, uid);
	g_assert_nonnull(text);
	g_assert_true(g_str_has_prefix(text, "TQCERT (uid "));
	g_assert_nonnull(strstr(text, " active"));
	g_assert_nonnull(strstr(text, "tasks set: "));
	g_assert_nonnull(strstr(text, "item gem"));
	g_assert_nonnull(strstr(text, ": carried"));
	g_assert_nonnull(strstr(text, "foe ghoul"));
	g_assert_nonnull(strstr(text, ": 1 killed"));
	g_assert_nonnull(strstr(text, "place ruin"));
	g_assert_nonnull(strstr(text, "the player is here"));
	g_assert_nonnull(strstr(text, "person gate"));
	g_assert_nonnull(strstr(text, "placed at building"));

	/* --- back to the innkeeper with the gem: travel, the tavern's door --- */
	g_assert_true(lf_quest_certify_meet(f->session, uid, "gate", &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_world_get_space(world(f)), ==, LF_SPACE_INTERIOR);
	g_assert_true(lf_world_get_map_pixel(world(f), &x, &y));
	g_assert_cmpint(x, ==, LF_TS_TOWN_X);
	run(f, 30);
	g_assert_true(lf_quest_recorder_has_task(f->recorder, LF_TM7_CERT_QUEST, "done"));
	g_assert_true(lf_quest_recorder_has_message(f->recorder, LF_TM7_CERT_QUEST, LF_TM7_CERT_DONE));
	g_assert_true(lf_quest_recorder_has_ended(f->recorder, LF_TM7_CERT_QUEST, &success));

	/* the recorder saw the run in order */
	log = lf_quest_recorder_get_log(f->recorder);
	g_assert_true(g_str_has_prefix(log, "started:" LF_TM7_CERT_QUEST ":"));
	g_assert_nonnull(strstr(log, "task:" LF_TM7_CERT_QUEST ":met:1"));
	g_assert_true(strstr(log, "task:" LF_TM7_CERT_QUEST ":met:1") <
	              strstr(log, "task:" LF_TM7_CERT_QUEST ":slain:1"));
	g_assert_true(strstr(log, "task:" LF_TM7_CERT_QUEST ":slain:1") <
	              strstr(log, "ended:" LF_TM7_CERT_QUEST ":"));

	/* the run is over: the actions refuse it, the description remains */
	g_assert_false(lf_quest_certify_meet(f->session, uid, "gate", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	run(f, 30);
	g_clear_pointer(&text, g_free);
	text = lf_quest_certify_describe(f->session, uid);
	g_assert_nonnull(text);
}

/* ------------------------------------------------------------------ */
/* errors                                                              */
/* ------------------------------------------------------------------ */

/* unknown runs and symbols, resources of another kind, an unplaced person */
static void
test_errors(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	guint64 uid;
	LfSpace space;

	(void)data;
	uid = start_cert(f);
	space = lf_world_get_space(world(f));

	/* an unknown run */
	g_assert_false(lf_quest_certify_goto(f->session, 999999, "ruin", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	g_assert_null(lf_quest_certify_describe(f->session, 999999));

	/* an unknown symbol */
	g_assert_false(lf_quest_certify_take(f->session, uid, "nothing", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_assert_nonnull(strstr(error->message, "no resource nothing"));
	g_clear_error(&error);

	/* each action wants its own kind */
	g_assert_false(lf_quest_certify_goto(f->session, uid, "gate", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_assert_nonnull(strstr(error->message, "not a place"));
	g_clear_error(&error);
	g_assert_false(lf_quest_certify_meet(f->session, uid, "inn", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	g_assert_false(lf_quest_certify_defeat(f->session, uid, "gem", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	g_assert_false(lf_quest_certify_take(f->session, uid, "ghoul", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	/* none of that moved the player */
	g_assert_cmpint(lf_world_get_space(world(f)), ==, space);

	/* a person the quest never placed stands nowhere (the world has no home NPCs) */
	g_assert_false(lf_quest_certify_meet(f->session, uid, "stranger", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_assert_nonnull(strstr(error->message, "does not stand"));
	g_clear_error(&error);
	g_assert_false(task(f, uid, "met"));

	/* nothing was set by the failures */
	run(f, 12);
	g_assert_false(task(f, uid, "slain"));
	g_assert_false(task(f, uid, "done"));

	/* a dead player does nothing */
	lf_entity_die(LF_ENTITY(lf_session_get_player(f->session)), NULL);
	g_assert_true(lf_session_is_player_dead(f->session));
	g_assert_false(lf_quest_certify_goto(f->session, uid, "ruin", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
}

/* a foe the quest has not spawned anywhere yet, and one already dead */
static void
test_defeat_unspawned(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfQswPlacement *placement;
	guint64 uid;
	guint i;

	(void)data;
	uid = start_cert(f);

	/* forget the placement: no site to go to, nothing spawned */
	for (i = 0; i < f->qworld->placements->len; i++) {
		placement = (LfQswPlacement *)g_ptr_array_index(f->qworld->placements, i);
		if (placement->uid == uid &&
		    placement->resource == (guint)lf_quest_find_resource(
		        lf_quest_machine_get_quest(f->machine, uid), "ghoul")) {
			g_ptr_array_remove_index(f->qworld->placements, i);
			break;
		}
	}
	g_assert_false(lf_quest_certify_defeat(f->session, uid, "ghoul", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_assert_nonnull(strstr(error->message, "is spawned"));
	g_clear_error(&error);
	g_assert_cmpint(lf_quest_machine_get_foe_kills(f->machine, uid, "ghoul"), ==, 0);
}

/* goto a place the player is at already stays; an item placed nowhere */
static void
test_goto_here_and_item_nowhere(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfQswPlacement *placement;
	guint64 uid;
	guint64 seconds;
	guint i;

	(void)data;
	uid = start_cert(f);
	g_assert_true(lf_quest_certify_goto(f->session, uid, "inn", &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_world_get_space(world(f)), ==, LF_SPACE_INTERIOR);
	seconds = lf_world_time_to_seconds(lf_session_get_world_time(f->session));
	g_assert_true(lf_quest_certify_goto(f->session, uid, "inn", &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_world_time_to_seconds(lf_session_get_world_time(f->session)), ==, seconds);

	/* without its placement the gem lies nowhere: a person may hand it over */
	for (i = 0; i < f->qworld->placements->len; i++) {
		placement = (LfQswPlacement *)g_ptr_array_index(f->qworld->placements, i);
		if (placement->uid == uid &&
		    placement->resource == (guint)lf_quest_find_resource(
		        lf_quest_machine_get_quest(f->machine, uid), "gem")) {
			g_ptr_array_remove_index(f->qworld->placements, i);
			break;
		}
	}
	g_assert_false(lf_quest_certify_take(f->session, uid, "gem", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_assert_nonnull(strstr(error->message, "person may hand it over"));
	g_clear_error(&error);
}

/* ------------------------------------------------------------------ */
/* lf.test from a Lua script                                           */
/* ------------------------------------------------------------------ */

static const gchar certify_lua[] =
	"local uid = nil\n"
	"for entry in string.gmatch(lf.quest.list(), '[^,]+') do\n"
	"  local u, q = string.match(entry, '^(%d+):([^:]*):')\n"
	"  if q == 'TQCERT' then uid = tonumber(u) end\n"
	"end\n"
	"assert(uid ~= nil, 'TQCERT runs')\n"
	"local step = 0\n"
	"function tick(ev)\n"
	"  step = step + 1\n"
	"  if step == 1 then\n"
	"    assert(lf.test.quest_watch())\n"
	"    assert(lf.test.quest_meet(uid, 'gate'))\n"
	"  elseif step == 10 then\n"
	"    assert(lf.test.quest_task_seen('TQCERT', 'met'))\n"
	"    assert(lf.test.quest_ended('TQCERT') == nil)\n"
	"    assert(lf.test.quest_goto(uid, '_ruin_'))\n"
	"    assert(lf.world.space() == 'dungeon')\n"
	"    assert(lf.test.quest_defeat(uid, 'ghoul'))\n"
	"    assert(lf.test.quest_take(uid, 'gem'))\n"
	"    assert(lf.quest.has_item(uid, 'gem'))\n"
	"    local ok, err = pcall(lf.test.quest_take, uid, 'nothing')\n"
	"    assert(not ok and string.find(tostring(err), 'no resource'), 'errors raise')\n"
	"    assert(string.find(lf.test.quest_describe(uid), 'TQCERT', 1, true))\n"
	"    assert(lf.test.quest_meet(uid, 'gate'))\n"
	"  elseif step == 40 then\n"
	"    assert(lf.test.quest_message_seen('TQCERT', 1011))\n"
	"    assert(lf.test.quest_message_seen(nil, 1011))\n"
	"    assert(lf.test.quest_ended('TQCERT') ~= nil)\n"
	"    assert(string.find(lf.test.quest_log(), 'task:TQCERT:slain:1', 1, true))\n"
	"    lf.test.quit(0)\n"
	"  end\n"
	"end\n"
	"lf.on('post-update', 'tick')\n";

static void
test_script(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(LfModHost) host = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *owner = NULL;
	guint i;

	(void)data;
	if (!lrg_scripting_manager_is_available(lrg_scripting_manager_get_default(),
	                                        LRG_SCRIPT_LANGUAGE_LUA)) {
		g_test_skip("the lua scripting backend is not built into libregnum");
		return;
	}
	start_cert(f);
	host = lf_mod_host_new(lf_session_get_config(f->session), lf_session_get_hooks(f->session),
	                       NULL);
	lf_mod_host_set_session(host, f->session);
	path = g_build_filename(f->world.root, "certify.lua", NULL);
	g_assert_true(g_file_set_contents(path, certify_lua, -1, &error));
	g_assert_no_error(error);
	owner = lf_mod_host_load_script_file(host, path, &error);
	g_assert_no_error(error);
	g_assert_nonnull(owner);
	for (i = 0; i < 120 && !lf_session_get_quit_requested(f->session, NULL); i++)
		run(f, 1);
	{
		gint code;

		g_assert_true(lf_session_get_quit_requested(f->session, &code));
		g_assert_cmpint(code, ==, 0);
	}
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add("/certify/play-through", Fx, NULL, fx_setup, test_play_through, fx_teardown);
	g_test_add("/certify/errors", Fx, NULL, fx_setup, test_errors, fx_teardown);
	g_test_add("/certify/defeat-unspawned", Fx, NULL, fx_setup, test_defeat_unspawned,
	           fx_teardown);
	g_test_add("/certify/goto-here-item-nowhere", Fx, NULL, fx_setup,
	           test_goto_here_and_item_nowhere, fx_teardown);
	g_test_add("/certify/script", Fx, NULL, fx_setup, test_script, fx_teardown);
	return g_test_run();
}
