/*
 * test-living.c - the living world (M13 unit U13.6)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Day plans by role and hour, the schedules inside buildings (keepers,
 * sleepers on beds, tavern patrons) and in the streets, parties walking
 * a synthetic road graph over game time, near and far, caravan trade,
 * bandits, raids and their defenders' seam, the save state's round trip
 * and refusals, and lf.living from Lua.  Hermetic: the session fixture's
 * synthetic ARENA2 in isolated directories.
 */

#include <librefall.h>
#include <libregnum.h>
#include <math.h>
#include <string.h>

#include "living/lf-living-private.h"
#include "entity/lf-npc-private.h"
#include "fixtures/lf-test-m3.h"
#include "fixtures/lf-test-m6.h"
#include "fixtures/lf-test-session.h"
#include "fixtures/lf-test-data.h"
#include "fixtures/lf-test-writer.h"
#include "fixtures/lf-test-world.h"

#define W  (LF_MAP_PIXEL_WIDTH)
#define H  (LF_MAP_PIXEL_HEIGHT)
#define DT (0.0166)

/* the hour of the session's clock, the day kept */
static void
set_hour(
	LfSession *session,
	gint       hour
){
	LfWorldTime *clock;

	clock = lf_session_get_world_time(session);
	lf_world_time_set(clock, (gint)lf_world_time_get_year(clock), (gint)lf_world_time_get_month(clock),
	                  (gint)lf_world_time_get_day(clock), hour, 0, 0.0);
}

/* =========================================================================
 * Day plans (pure)
 * ========================================================================= */

static void
test_day_plan(void)
{
	guint32 seed;
	gint hour;
	guint owls;
	guint goers;

	/* --- roles --- */
	g_assert_cmpint(lf_day_plan_role_for(LF_NPC_SERVICE_MERCHANT, LF_BUILDING_TYPE_ARMORER), ==,
	                LF_LIVING_ROLE_SHOPKEEPER);
	g_assert_cmpint(lf_day_plan_role_for(LF_NPC_SERVICE_BANK, LF_BUILDING_TYPE_BANK), ==, LF_LIVING_ROLE_SHOPKEEPER);
	g_assert_cmpint(lf_day_plan_role_for(LF_NPC_SERVICE_TAVERN, LF_BUILDING_TYPE_TAVERN), ==,
	                LF_LIVING_ROLE_INNKEEPER);
	g_assert_cmpint(lf_day_plan_role_for(LF_NPC_SERVICE_GUILD, LF_BUILDING_TYPE_GUILD_HALL), ==,
	                LF_LIVING_ROLE_GUILD_MEMBER);
	g_assert_cmpint(lf_day_plan_role_for(LF_NPC_SERVICE_GUILD, LF_BUILDING_TYPE_TEMPLE), ==, LF_LIVING_ROLE_PRIEST);
	g_assert_cmpint(lf_day_plan_role_for(LF_NPC_SERVICE_TALK, LF_BUILDING_TYPE_PALACE), ==, LF_LIVING_ROLE_NOBLE);
	g_assert_cmpint(lf_day_plan_role_for(LF_NPC_SERVICE_TALK, LF_BUILDING_TYPE_HOUSE2), ==, LF_LIVING_ROLE_COMMONER);

	/* --- a shopkeeper works exactly the shop's hours, sleeps at night --- */
	for (hour = 0; hour < 24; hour++) {
		LfLivingActivity a;

		a = lf_day_plan_get_activity(LF_LIVING_ROLE_SHOPKEEPER, hour, 9, 18, 1234u);
		if (hour >= 9 && hour < 18)
			g_assert_cmpint(a, ==, LF_LIVING_ACTIVITY_WORK);
		else
			g_assert_cmpint(a, !=, LF_LIVING_ACTIVITY_WORK);
	}
	/* an open shop at dawn has its keeper even before they would wake */
	g_assert_cmpint(lf_day_plan_get_activity(LF_LIVING_ROLE_SHOPKEEPER, 4, 4, 5, 1u), ==, LF_LIVING_ACTIVITY_WORK);
	/* closed all day (open == close) */
	g_assert_cmpint(lf_day_plan_get_activity(LF_LIVING_ROLE_SHOPKEEPER, 12, 0, 0, 1u), !=, LF_LIVING_ACTIVITY_WORK);
	g_assert_cmpint(lf_day_plan_get_activity(LF_LIVING_ROLE_SHOPKEEPER, 2, 9, 18, 1u), ==, LF_LIVING_ACTIVITY_SLEEP);
	/* the innkeeper keeps the tavern round the clock */
	for (hour = 0; hour < 24; hour++)
		g_assert_cmpint(lf_day_plan_get_activity(LF_LIVING_ROLE_INNKEEPER, hour, -1, -1, 7u), ==,
		                LF_LIVING_ACTIVITY_WORK);
	/* priests keep the temple 6 .. 20 while awake */
	g_assert_cmpint(lf_day_plan_get_activity(LF_LIVING_ROLE_PRIEST, 10, -1, -1, 3u), ==, LF_LIVING_ACTIVITY_TEMPLE);
	g_assert_cmpint(lf_day_plan_get_activity(LF_LIVING_ROLE_PRIEST, 1, -1, -1, 3u), ==, LF_LIVING_ACTIVITY_SLEEP);
	/* nobles stay at court */
	g_assert_cmpint(lf_day_plan_get_activity(LF_LIVING_ROLE_NOBLE, 12, -1, -1, 3u), ==, LF_LIVING_ACTIVITY_HOME);

	/* --- tempers: bed and wake hours, tavern-goers, the watch's shifts --- */
	owls = 0;
	goers = 0;
	for (seed = 0; seed < 300u; seed++) {
		LfLivingActivity evening;
		gint wake;
		gint bed;
		gint patrol;

		wake = lf_day_plan_get_wake_hour(LF_LIVING_ROLE_COMMONER, seed);
		bed = lf_day_plan_get_bed_hour(LF_LIVING_ROLE_COMMONER, seed);
		g_assert_cmpint(wake, >=, 5);
		g_assert_cmpint(wake, <=, 7);
		g_assert_cmpint(bed, >=, 21);
		g_assert_cmpint(bed, <=, 23);
		owls += bed == 23;
		g_assert_false(lf_day_plan_is_awake(LF_LIVING_ROLE_COMMONER, 3, seed));
		g_assert_true(lf_day_plan_is_awake(LF_LIVING_ROLE_COMMONER, 12, seed));
		g_assert_cmpint(lf_day_plan_get_activity(LF_LIVING_ROLE_COMMONER, 3, -1, -1, seed), ==,
		                LF_LIVING_ACTIVITY_SLEEP);
		evening = lf_day_plan_get_activity(LF_LIVING_ROLE_COMMONER, 19, -1, -1, seed);
		g_assert_true(evening == LF_LIVING_ACTIVITY_TAVERN || evening == LF_LIVING_ACTIVITY_HOME);
		g_assert_cmpint(evening == LF_LIVING_ACTIVITY_TAVERN, ==, lf_day_plan_goes_to_tavern(seed));
		goers += evening == LF_LIVING_ACTIVITY_TAVERN;
		g_assert_true(lf_day_plan_get_activity(LF_LIVING_ROLE_COMMONER, 10, -1, -1, seed) ==
		              LF_LIVING_ACTIVITY_ERRAND ||
		              lf_day_plan_get_activity(LF_LIVING_ROLE_COMMONER, 10, -1, -1, seed) == LF_LIVING_ACTIVITY_HOME);

		/* the watch patrols exactly eight hours a day, then sleeps eight */
		patrol = 0;
		for (hour = 0; hour < 24; hour++) {
			if (lf_day_plan_get_activity(LF_LIVING_ROLE_WATCH, hour, -1, -1, seed) == LF_LIVING_ACTIVITY_PATROL)
				patrol++;
		}
		g_assert_cmpint(patrol, ==, 8);
	}
	g_assert_cmpuint(owls, >, 50);
	g_assert_cmpuint(owls, <, 200);
	g_assert_cmpuint(goers, >, 70);   /* about two in five */
	g_assert_cmpuint(goers, <, 170);

	/* --- presence --- */
	g_assert_cmpint(lf_day_plan_get_presence(LF_LIVING_ACTIVITY_SLEEP, LF_LIVING_ROLE_COMMONER, LF_BUILDING_TYPE_HOUSE3),
	                ==, LF_LIVING_PRESENCE_ASLEEP);
	g_assert_cmpint(lf_day_plan_get_presence(LF_LIVING_ACTIVITY_SLEEP, LF_LIVING_ROLE_SHOPKEEPER,
	                                         LF_BUILDING_TYPE_ARMORER), ==, LF_LIVING_PRESENCE_AWAY);
	g_assert_cmpint(lf_day_plan_get_presence(LF_LIVING_ACTIVITY_HOME, LF_LIVING_ROLE_SHOPKEEPER,
	                                         LF_BUILDING_TYPE_ARMORER), ==, LF_LIVING_PRESENCE_AWAY);
	g_assert_cmpint(lf_day_plan_get_presence(LF_LIVING_ACTIVITY_WORK, LF_LIVING_ROLE_SHOPKEEPER,
	                                         LF_BUILDING_TYPE_ARMORER), ==, LF_LIVING_PRESENCE_PRESENT);
	g_assert_cmpint(lf_day_plan_get_presence(LF_LIVING_ACTIVITY_TAVERN, LF_LIVING_ROLE_COMMONER,
	                                         LF_BUILDING_TYPE_TAVERN), ==, LF_LIVING_PRESENCE_PRESENT);
	g_assert_cmpint(lf_day_plan_get_presence(LF_LIVING_ACTIVITY_TAVERN, LF_LIVING_ROLE_COMMONER,
	                                         LF_BUILDING_TYPE_HOUSE1), ==, LF_LIVING_PRESENCE_AWAY);
	g_assert_cmpint(lf_day_plan_get_presence(LF_LIVING_ACTIVITY_TEMPLE, LF_LIVING_ROLE_PRIEST,
	                                         LF_BUILDING_TYPE_TEMPLE), ==, LF_LIVING_PRESENCE_PRESENT);
	g_assert_cmpint(lf_day_plan_get_presence(LF_LIVING_ACTIVITY_ERRAND, LF_LIVING_ROLE_COMMONER,
	                                         LF_BUILDING_TYPE_HOUSE1), ==, LF_LIVING_PRESENCE_AWAY);
	g_assert_true(lf_day_plan_is_residence(LF_BUILDING_TYPE_HOUSE6));
	g_assert_true(lf_day_plan_is_residence(LF_BUILDING_TYPE_PALACE));
	g_assert_false(lf_day_plan_is_residence(LF_BUILDING_TYPE_TAVERN));

	/* --- the streets and the taverns by the hour --- */
	g_assert_cmpfloat(lf_day_plan_street_share(2), ==, 0.0);
	g_assert_cmpfloat(lf_day_plan_street_share(12), ==, 1.0);
	g_assert_cmpfloat(lf_day_plan_street_share(20), >, 0.0);
	g_assert_cmpfloat(lf_day_plan_street_share(20), <, lf_day_plan_street_share(17));
	g_assert_cmpfloat(lf_day_plan_street_share(36), ==, lf_day_plan_street_share(12));
	for (seed = 0; seed < 50u; seed++) {
		g_assert_cmpuint(lf_day_plan_tavern_patrons(20, seed), >=, 3u);
		g_assert_cmpuint(lf_day_plan_tavern_patrons(20, seed), <=, LF_DAY_PLAN_MAX_PATRONS);
		g_assert_cmpuint(lf_day_plan_tavern_patrons(4, seed), ==, 0u);
		g_assert_cmpuint(lf_day_plan_tavern_patrons(9, seed), <=, 1u);
	}
	g_assert_true(lf_day_plan_is_bed_model(41000));
	g_assert_true(lf_day_plan_is_bed_model(41002));
	g_assert_false(lf_day_plan_is_bed_model(41003));
	g_assert_false(lf_day_plan_is_bed_model(1000));
}

/* =========================================================================
 * Schedules inside buildings
 * ========================================================================= */

typedef struct {
	LfTsWorld   world;
	LfSession  *session;
	LfLocation *docks;
	guint       activated;
	guint       activity_hooks;
	gchar      *forced;      /* LF_HOOK_LIVING_ACTIVITY replaces the activity with this */
} SchedFixture;

static void
on_activated(
	LfNpcManager *npcs,
	LfNpc        *npc,
	gint          service,
	gpointer      user_data
){
	(void)npcs;
	(void)npc;
	(void)service;
	((SchedFixture *)user_data)->activated++;
}

static gboolean
on_activity(
	LfHookEvent *event,
	gpointer     user_data
){
	SchedFixture *f;

	f = (SchedFixture *)user_data;
	f->activity_hooks++;
	g_assert_nonnull(lf_hook_event_get_string(event, "role"));
	g_assert_nonnull(lf_hook_event_get_string(event, "activity"));
	if (f->forced != NULL)
		lf_hook_event_set_string(event, "activity", f->forced);
	return FALSE;
}

/* the interior fixture's ARCH3D.BSA with one more model (a bed) */
static void
add_bed_model(
	const gchar *arena2,
	guint32      bed
){
	g_autoptr(GBytes) arch3d = NULL;
	g_autoptr(GBytes) plain = NULL;
	g_autoptr(GBytes) door = NULL;
	g_autoptr(GBytes) prop = NULL;
	g_autoptr(GBytes) action_door = NULL;
	g_autoptr(GBytes) frame = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *path = NULL;
	guint32 ids[5];
	GBytes *records[5];

	plain = lf_td_quad_model(210, 1, 8, 4);
	door = lf_td_quad_model(74, 0, 8, 8);
	prop = lf_td_quad_model_at(64, 0, 8, 8, 5.0f);
	action_door = lf_td_quad_model(210, 2, 8, 4);
	frame = lf_td_quad_model_at(64, 0, 8, 8, 5.0f);
	ids[0] = 1000;
	ids[1] = 2000;
	ids[2] = 3000;
	ids[3] = 9001;
	ids[4] = bed;
	records[0] = plain;
	records[1] = door;
	records[2] = prop;
	records[3] = action_door;
	records[4] = frame;
	arch3d = lf_tw_bsa_numbers(5, ids, records);
	path = g_build_filename(arena2, "ARCH3D.BSA", NULL);
	g_assert_true(g_file_set_contents(path, (const gchar *)g_bytes_get_data(arch3d, NULL),
	                                  (gssize)g_bytes_get_size(arch3d), &error));
	g_assert_no_error(error);
}

static void
sched_setup(
	SchedFixture *f,
	guint8        store_type,
	guint32       extra_model,
	gboolean      schedules
){
	g_autoptr(GError) error = NULL;
	LfMapsFile *maps;
	guint r;
	guint l;

	memset(f, 0, sizeof(*f));
	lf_ts_world_setup(&f->world);
	lf_tm6_set_people_store(store_type, extra_model);
	lf_tm6_add_people_data(f->world.arena2);
	lf_tm6_set_people_store(LF_TM6_PEOPLE_STORE_TYPE, 0);
	if (extra_model != 0)
		add_bed_model(f->world.arena2, extra_model);
	g_object_set(f->world.config, "living-schedules", schedules, NULL);
	f->session = lf_ts_world_new_session(&f->world);
	g_assert_nonnull(lf_living_get_for_session(f->session));
	maps = lf_world_get_maps(lf_session_get_world(f->session));
	g_assert_true(lf_maps_file_find_location(maps, NULL, LF_TS_TOWN_NAME, &r, &l, &error));
	f->docks = lf_maps_file_get_location(maps, r, l, &error);
	g_assert_no_error(error);
	g_signal_connect(lf_session_get_npcs(f->session), "npc-activated", G_CALLBACK(on_activated), f);
	lf_hook_bus_connect(f->world.hooks, LF_HOOK_LIVING_ACTIVITY, on_activity, f, NULL, 0);
}

static void
sched_teardown(SchedFixture *f)
{
	g_clear_pointer(&f->docks, lf_location_unref);
	g_clear_object(&f->session);
	lf_ts_world_teardown(&f->world);
	g_free(f->forced);
}

/* into building 1 at @hour; the people of the space */
static guint
enter_at(
	SchedFixture *f,
	gint          hour
){
	g_autoptr(GError) error = NULL;
	LfWorld *world;
	gboolean ok;

	world = lf_session_get_world(f->session);
	set_hour(f->session, hour);
	g_assert_true(lf_world_teleport_map_pixel(world, LF_TS_TOWN_X, LF_TS_TOWN_Y, LF_ARRIVAL_ORIGIN, &error));
	g_assert_no_error(error);
	ok = lf_world_enter_building(world, f->docks, 0, 0, LF_TM6_PEOPLE_STORE, -1, &error);
	g_assert_no_error(error);
	g_assert_true(ok);
	g_assert_cmpint(lf_world_get_space(world), ==, LF_SPACE_INTERIOR);
	return lf_npc_manager_get_count(lf_session_get_npcs(f->session));
}

/* the store: its keeper keeps its hours; a customer shops while it is open */
static void
test_schedules_store(void)
{
	SchedFixture f;
	LfNpcManager *npcs;
	guint i;

	sched_setup(&f, LF_TM6_PEOPLE_STORE_TYPE, 0, TRUE);
	npcs = lf_session_get_npcs(f.session);
	g_assert_cmpuint(enter_at(&f, 12), ==, 2);
	g_assert_cmpuint(f.activity_hooks, ==, 2);
	for (i = 0; i < lf_npc_manager_get_count(npcs); i++)
		g_assert_false(lf_living_npc_is_asleep(lf_npc_manager_get_npc(npcs, i)));
	/* closed at 3: nobody sleeps in a shop */
	g_assert_cmpuint(enter_at(&f, 3), ==, 0);

	/* a mod sends everyone to bed at noon */
	f.forced = g_strdup("sleep");
	g_assert_cmpuint(enter_at(&f, 12), ==, 0);
	g_free(f.forced);
	f.forced = g_strdup("work");
	g_assert_cmpuint(enter_at(&f, 12), ==, 2);
	sched_teardown(&f);

	/* --- off: the classic doors alone (open: both, closed: none) --- */
	sched_setup(&f, LF_TM6_PEOPLE_STORE_TYPE, 0, FALSE);
	g_assert_cmpuint(enter_at(&f, 12), ==, 2);
	g_assert_cmpuint(enter_at(&f, 3), ==, 0);
	g_assert_cmpuint(f.activity_hooks, ==, 0);
	sched_teardown(&f);
}

/* a house at night: the household abed, the first on the bed, a click answers "asleep" */
static void
test_schedules_sleep(void)
{
	SchedFixture f;
	g_autoptr(GError) error = NULL;
	g_autoptr(GArray) beds = NULL;
	LfNpcManager *npcs;
	LfNpc *sleeper;
	LfScene *scene;
	gfloat p[3];
	guint asleep;
	guint on_bed;
	guint i;

	sched_setup(&f, LF_BUILDING_TYPE_HOUSE2, LF_DAY_PLAN_BED_MODEL_FIRST, TRUE);
	npcs = lf_session_get_npcs(f.session);
	g_assert_cmpuint(enter_at(&f, 2), ==, 2);
	scene = lf_world_get_scene(lf_session_get_world(f.session));
	asleep = 0;
	on_bed = 0;
	sleeper = NULL;
	for (i = 0; i < lf_npc_manager_get_count(npcs); i++) {
		LfNpc *npc;
		guint flat;

		npc = lf_npc_manager_get_npc(npcs, i);
		if (!lf_living_npc_is_asleep(npc))
			continue;
		asleep++;
		g_assert_cmpint(lf_npc_get_service(npc), ==, LF_NPC_SERVICE_NONE);
		/* lying down: the billboard is hidden */
		if (lf_npc_manager_get_flat_index(npcs, npc, &flat))
			g_assert_false(lf_scene_get_flat_visible(scene, flat));
		lf_npc_get_position(npc, p);
		if (fabsf(p[0] - 800.0f * LF_WORLD_SCALE) < 1e-3f && fabsf(p[2] + 500.0f * LF_WORLD_SCALE) < 1e-3f) {
			on_bed++;
			sleeper = npc;
		}
	}
	g_assert_cmpuint(asleep, ==, 2);
	g_assert_cmpuint(on_bed, ==, 1);   /* one bed: the other sleeps where they stand */
	/* G2: the one on the bed lies on it (its flat laid on the bed's top) */
	g_assert_cmpuint(lf_npc_manager_get_pose_count(npcs, FALSE), ==, 1);
	g_assert_nonnull(sleeper);
	g_assert_true(lf_npc_manager_click(npcs, f.session, sleeper, LF_ACTIVATION_MODE_TALK, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(f.activated, ==, 0);

	/* --- by day the house is open: one may be out on an errand, none asleep --- */
	g_assert_cmpuint(enter_at(&f, 10), <=, 2);
	for (i = 0; i < lf_npc_manager_get_count(npcs); i++)
		g_assert_false(lf_living_npc_is_asleep(lf_npc_manager_get_npc(npcs, i)));
	sched_teardown(&f);

	/* --- classic: the closed house hides its people --- */
	sched_setup(&f, LF_BUILDING_TYPE_HOUSE2, LF_DAY_PLAN_BED_MODEL_FIRST, FALSE);
	g_assert_cmpuint(enter_at(&f, 2), ==, 0);
	sched_teardown(&f);
}

/* a tavern fills in the evening */
static void
test_schedules_tavern(void)
{
	SchedFixture f;
	g_autoptr(GHashTable) ids = NULL;
	LfNpcManager *npcs;
	guint evening;
	guint dawn;
	guint patrons;
	guint i;

	sched_setup(&f, LF_BUILDING_TYPE_TAVERN, 0, TRUE);
	npcs = lf_session_get_npcs(f.session);
	dawn = enter_at(&f, 4);
	evening = enter_at(&f, 20);
	g_assert_cmpuint(evening, >, dawn);
	ids = g_hash_table_new_full(g_int64_hash, g_int64_equal, g_free, NULL);
	patrons = 0;
	for (i = 0; i < lf_npc_manager_get_count(npcs); i++) {
		LfNpc *npc;
		guint64 *id;

		npc = lf_npc_manager_get_npc(npcs, i);
		id = g_new(guint64, 1);
		*id = lf_npc_get_load_id(npc);
		g_assert_false(g_hash_table_contains(ids, id));
		g_hash_table_add(ids, id);
		if (lf_npc_get_service(npc) == LF_NPC_SERVICE_TALK && lf_npc_get_building_key(npc) ==
		    lf_building_directory_make_key(0, 0, LF_TM6_PEOPLE_STORE))
			patrons++;
	}
	g_assert_cmpuint(patrons, >=, 1);
	g_assert_cmpuint(evening - dawn, <=, LF_DAY_PLAN_MAX_PATRONS + 2u);
	sched_teardown(&f);
}

/* the walkers allowed out by the hour */
static void
test_schedules_streets(void)
{
	SchedFixture f;

	sched_setup(&f, LF_TM6_PEOPLE_STORE_TYPE, 0, FALSE);
	set_hour(f.session, 20);
	g_assert_cmpuint(lf_living_street_allowance(f.session, 24, TRUE), ==, 24);
	g_assert_cmpuint(lf_living_street_allowance(f.session, 24, FALSE), ==, 0);
	g_object_set(f.world.config, "living-schedules", TRUE, NULL);
	g_assert_cmpuint(lf_living_street_allowance(f.session, 24, FALSE), ==, 8);   /* 0.30 of 24, rounded up */
	set_hour(f.session, 12);
	g_assert_cmpuint(lf_living_street_allowance(f.session, 24, TRUE), ==, 24);
	set_hour(f.session, 3);
	g_assert_cmpuint(lf_living_street_allowance(f.session, 24, FALSE), ==, 0);
	set_hour(f.session, 6);
	g_assert_cmpuint(lf_living_street_allowance(f.session, 24, TRUE), ==, 5);
	sched_teardown(&f);
}

/* =========================================================================
 * The roads
 * ========================================================================= */

typedef struct {
	LfTsWorld      world;
	LfSession     *session;
	LfLiving      *living;
	gchar         *saves;
	guint          spawned;
	guint          removed;
	guint          announced;
	guint          ended;
	guint          trades;
	gint           trade_key;
	gboolean       goods;
	gboolean       call_off;
	gint           defenders;   /* -1: leave the hook's value */
	gchar         *outcome;
	gint           ended_defenders;
} RoadFixture;

static gboolean
on_spawned(
	LfHookEvent *event,
	gpointer     user_data
){
	RoadFixture *f;

	f = (RoadFixture *)user_data;
	g_assert_true(LF_IS_LIVING_GROUP(lf_hook_event_get_subject(event)));
	g_assert_cmpint(lf_hook_event_get_int(event, "members", 0), >, 0);
	f->spawned++;
	return FALSE;
}

static gboolean
on_attacked(
	LfHookEvent *event,
	gpointer     user_data
){
	g_assert_cmpint(lf_hook_event_get_int(event, "bandits", 0), >=, 6);
	return ((RoadFixture *)user_data)->call_off;
}

static gboolean
on_announced(
	LfHookEvent *event,
	gpointer     user_data
){
	g_assert_nonnull(lf_hook_event_get_string(event, "town"));
	g_assert_cmpfloat(lf_hook_event_get_double(event, "hours", 0.0), >, 0.0);
	((RoadFixture *)user_data)->announced++;
	return FALSE;
}

static gboolean
on_defend(
	LfHookEvent *event,
	gpointer     user_data
){
	RoadFixture *f;

	f = (RoadFixture *)user_data;
	g_assert_cmpint(lf_hook_event_get_int(event, "attackers", 0), >, 0);
	if (f->defenders >= 0)
		lf_hook_event_set_int(event, "defenders", f->defenders);
	return FALSE;
}

static gboolean
on_ended(
	LfHookEvent *event,
	gpointer     user_data
){
	RoadFixture *f;

	f = (RoadFixture *)user_data;
	f->ended++;
	g_free(f->outcome);
	f->outcome = g_strdup(lf_hook_event_get_string(event, "outcome"));
	f->ended_defenders = (gint)lf_hook_event_get_int(event, "defenders", -1);
	return FALSE;
}

static void
on_removed(
	LfLiving      *living,
	LfLivingGroup *group,
	gpointer       user_data
){
	(void)living;
	(void)group;
	((RoadFixture *)user_data)->removed++;
}

static void
on_trade(
	LfLiving      *living,
	LfLivingGroup *group,
	gint           key,
	gboolean       goods,
	gpointer       user_data
){
	RoadFixture *f;

	(void)living;
	(void)group;
	f = (RoadFixture *)user_data;
	f->trades++;
	f->trade_key = key;
	f->goods = goods;
}

/* cities on row 200 at 100 (the fixture's town), 106 and 112 */
static LfRoadNetwork *
row_network(LfSession *session)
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
	heights = g_new(guint8, W * H);
	water = g_new0(guint8, W * H);
	for (y = 0; y < H; y++) {
		for (x = 0; x < W; x++)
			heights[y * W + x] = lf_woods_file_get_height_value(woods, x, y);
	}
	for (x = 0; x < 50; x++)
		water[150 * W + x] = 1;
	net = lf_road_network_build(nodes, G_N_ELEMENTS(nodes), heights, water, &error);
	g_assert_no_error(error);
	for (x = 100; x <= 112; x++)
		g_assert_cmpint(lf_road_network_get_kind(net, x, 200), ==, LF_ROAD_KIND_ROAD);
	return net;
}

static void
road_setup(
	RoadFixture   *f,
	gconstpointer  data
){
	g_autoptr(LfNewGameOptions) options = NULL;
	g_autoptr(LfRoadNetwork) net = NULL;
	g_autoptr(GError) error = NULL;
	LfArrivalPoint arrival;
	LfWorld *world;

	(void)data;
	memset(f, 0, sizeof(*f));
	f->defenders = -1;
	lf_ts_world_setup(&f->world);
	/* the town's blocks with their buildings (the damage picks among them) */
	g_free(lf_tl_make_spaces_world(f->world.root));
	lf_tm_add_m3_data(f->world.arena2);
	f->saves = g_build_filename(f->world.root, "saves", NULL);
	/* a fixed seed: the living world's stream follows the session's seed,
	 * and a clock seed made the spawning and Lua cases flaky (M13
	 * integration) */
	g_object_set(f->world.config, "saves-dir", f->saves, "start-in-dungeon", FALSE, "start-tutorial", FALSE,
	             "debug-seed", 13, NULL);
	f->session = lf_ts_world_new_session(&f->world);
	options = lf_new_game_options_new_from_config(f->world.config);
	g_assert_true(lf_new_game_start(f->session, options, &error));
	g_assert_no_error(error);
	f->living = lf_living_get_for_session(f->session);
	g_assert_nonnull(f->living);
	net = row_network(f->session);
	lf_living_set_roads(f->living, net);
	g_assert_true(lf_living_get_roads(f->living) == net);
	lf_living_add_town(f->living, "Alpha", 100, 200, LF_LOCATION_TYPE_TOWN_CITY);
	lf_living_add_town(f->living, "Beta", 106, 200, LF_LOCATION_TYPE_TOWN_HAMLET);
	lf_living_add_town(f->living, "Gamma", 112, 200, LF_LOCATION_TYPE_TOWN_CITY);
	g_assert_cmpuint(lf_living_get_town_count(f->living), ==, 3);

	/* outside Alpha (the fixture's town), at ten in the morning */
	world = lf_session_get_world(f->session);
	g_assert_true(lf_world_teleport_map_pixel(world, LF_TS_TOWN_X, LF_TS_TOWN_Y, LF_ARRIVAL_ORIGIN, &error));
	g_assert_no_error(error);
	g_assert_true(lf_world_get_arrival(world, &arrival));
	lf_session_teleport_player(f->session, arrival.position);
	set_hour(f->session, 10);
	lf_session_step(f->session, DT);

	lf_hook_bus_connect(f->world.hooks, LF_HOOK_LIVING_GROUP_SPAWNED, on_spawned, f, NULL, 0);
	lf_hook_bus_connect(f->world.hooks, LF_HOOK_CARAVAN_ATTACKED, on_attacked, f, NULL, 0);
	lf_hook_bus_connect(f->world.hooks, LF_HOOK_RAID_ANNOUNCED, on_announced, f, NULL, 0);
	lf_hook_bus_connect(f->world.hooks, LF_HOOK_RAID_DEFEND, on_defend, f, NULL, 0);
	lf_hook_bus_connect(f->world.hooks, LF_HOOK_RAID_ENDED, on_ended, f, NULL, 0);
	g_signal_connect(f->living, "group-removed", G_CALLBACK(on_removed), f);
	g_signal_connect(f->living, "trade-requested", G_CALLBACK(on_trade), f);
}

static void
road_teardown(
	RoadFixture   *f,
	gconstpointer  data
){
	(void)data;
	g_clear_object(&f->session);
	g_free(f->saves);
	g_free(f->outcome);
	lf_ts_world_teardown(&f->world);
}

/* the clock the living world simulates from, as a whole hour of the day */
static gint
living_hour(RoadFixture *f)
{
	g_autoptr(GVariant) state = NULL;
	guint64 clock;

	state = lf_living_save_state(f->living);
	g_variant_ref_sink(state);
	g_variant_get_child(state, 0, "t", &clock);
	return (gint)((clock / 3600u) % 24u);
}

/* spawning refusals and advancing along the route over game time */
static void
test_advance(
	RoadFixture   *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfLivingGroup *group;
	gdouble before;
	gdouble night;
	gdouble metres;
	gint x;
	gint y;
	gint hours;

	(void)data;
	g_assert_null(lf_living_spawn(f->living, LF_LIVING_GROUP_TRAVELLER, "Alpha", "Nowhere", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	g_assert_null(lf_living_spawn(f->living, LF_LIVING_GROUP_TRAVELLER, "Alpha", "alpha", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);

	group = lf_living_spawn(f->living, LF_LIVING_GROUP_TRAVELLER, "Alpha", "Gamma", &error);
	g_assert_no_error(error);
	g_assert_nonnull(group);
	g_assert_cmpuint(f->spawned, ==, 1);
	g_assert_cmpuint(lf_living_get_groups(f->living)->len, ==, 1);
	g_assert_true(lf_living_find_group(f->living, lf_living_group_get_id(group)) == group);
	g_assert_cmpstr(lf_living_group_get_origin(group), ==, "Alpha");
	g_assert_cmpstr(lf_living_group_get_destination(group), ==, "Gamma");
	g_assert_cmpuint(lf_road_route_get_length(lf_living_group_get_route(group)), ==, 13);
	/* twelve map pixels pixel centre to pixel centre */
	g_assert_cmpfloat_with_epsilon(lf_living_group_get_length(group), 12.0 * 819.2, 1.0);
	lf_living_group_get_map_pixel(group, &x, &y);
	g_assert_cmpint(x, ==, 100);
	g_assert_cmpint(y, ==, 200);

	/* --- an hour of walking by day --- */
	g_assert_cmpint(living_hour(f), ==, 10);
	lf_living_advance(f->living, 3600.0);
	metres = lf_living_group_get_travelled(group);
	g_assert_cmpfloat_with_epsilon(metres, LF_LIVING_WALK_SPEED * 3600.0, 1.0);
	lf_living_group_get_map_pixel(group, &x, &y);
	g_assert_cmpint(x, ==, 105);   /* 4320 m: past five pixels' centres of 819.2 m */
	g_assert_cmpint(y, ==, 200);

	/* --- they arrive (twelve pixels: under three hours), stay a day, leave --- */
	for (hours = 0; hours < 72 && lf_living_group_get_state(group) != LF_LIVING_STATE_ARRIVED; hours++)
		lf_living_advance(f->living, 600.0);
	g_assert_cmpint(lf_living_group_get_state(group), ==, LF_LIVING_STATE_ARRIVED);
	g_assert_cmpint(living_hour(f), ==, 12);
	g_assert_cmpfloat(lf_living_group_get_travelled(group), ==, lf_living_group_get_length(group));
	lf_living_group_get_map_pixel(group, &x, &y);
	g_assert_cmpint(x, ==, 112);
	lf_living_advance(f->living, LF_LIVING_STAY_SECONDS + 600.0);
	g_assert_cmpuint(lf_living_get_groups(f->living)->len, ==, 0);
	g_assert_cmpuint(f->removed, ==, 1);

	/* --- set out at 19: they camp the night where they are --- */
	while (living_hour(f) != 19)
		lf_living_advance(f->living, 600.0);
	group = lf_living_spawn(f->living, LF_LIVING_GROUP_CARAVAN, "Gamma", "Alpha", &error);
	g_assert_no_error(error);
	before = lf_living_group_get_travelled(group);
	lf_living_advance(f->living, 600.0);
	g_assert_cmpint(lf_living_group_get_state(group), ==, LF_LIVING_STATE_CAMPED);
	night = lf_living_group_get_travelled(group);
	g_assert_cmpfloat(night, ==, before);
	while (living_hour(f) != 6)
		lf_living_advance(f->living, 600.0);
	g_assert_cmpint(lf_living_group_get_state(group), ==, LF_LIVING_STATE_CAMPED);
	g_assert_cmpfloat(lf_living_group_get_travelled(group), ==, night);
	lf_living_advance(f->living, 2.0 * 3600.0);
	g_assert_cmpint(lf_living_group_get_state(group), ==, LF_LIVING_STATE_TRAVELLING);
	/* a caravan's pace is slower than a walker's */
	g_assert_cmpfloat(lf_living_group_get_travelled(group), >, 0.0);
	g_assert_cmpfloat(lf_living_group_get_travelled(group), <, LF_LIVING_WALK_SPEED * 3600.0 * 1.01);
}

/* new parties set out near the player when the options say so */
static void
test_spawning(
	RoadFixture   *f,
	gconstpointer  data
){
	GPtrArray *groups;
	guint i;

	(void)data;
	/* off by default: nothing ever sets out */
	lf_living_advance(f->living, 5.0 * 86400.0);
	g_assert_cmpuint(lf_living_get_groups(f->living)->len, ==, 0);

	g_object_set(f->world.config, "living-caravans", TRUE, "living-max-groups", 3, "living-bandit-chance", 0, NULL);
	lf_living_advance(f->living, 3.0 * 86400.0);
	groups = lf_living_get_groups(f->living);
	g_assert_cmpuint(groups->len, >, 0);
	g_assert_cmpuint(groups->len, <=, 3);
	for (i = 0; i < groups->len; i++) {
		LfLivingGroup *group;

		group = (LfLivingGroup *)g_ptr_array_index(groups, i);
		g_assert_cmpint(lf_living_group_get_kind(group), ==, LF_LIVING_GROUP_CARAVAN);
		g_assert_cmpint(lf_living_group_get_guards(group), >=, 2);
		g_assert_cmpint(lf_living_group_get_members(group), >, lf_living_group_get_guards(group));
		g_assert_cmpint(lf_living_group_get_gold(group), >=, 200);
	}
}

/* near the player a caravan stands in the world; walked away it does not */
static void
test_near_far(
	RoadFixture   *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfLivingGroup *caravan;
	LfLivingGroup *bandits;
	LfEntityManager *entities;
	gfloat feet[3];
	gfloat player[3];
	gint archive;
	gint record;
	guint before;
	guint i;

	(void)data;
	caravan = lf_living_spawn(f->living, LF_LIVING_GROUP_CARAVAN, "Alpha", "Gamma", &error);
	g_assert_no_error(error);
	g_assert_false(lf_living_group_is_near(caravan));
	lf_living_update_near(f->living);
	g_assert_true(lf_living_group_is_near(caravan));
	/* the members and the wagon's horse last */
	g_assert_cmpuint(lf_living_group_get_body_count(caravan), ==,
	                 (guint)lf_living_group_get_members(caravan) + 1u);
	g_assert_true(lf_living_group_get_body(caravan, lf_living_group_get_body_count(caravan) - 1, feet, NULL,
	                                       &archive, &record));
	g_assert_cmpint(archive, ==, 201);
	g_assert_true(lf_living_group_get_body(caravan, 0, feet, NULL, &archive, NULL));
	g_assert_cmpint(archive, ==, 399);   /* guards walk first */
	lf_session_get_player_position(f->session, player);
	g_assert_cmpfloat(hypotf(feet[0] - player[0], feet[2] - player[2]), <, 2.0f * 819.2f);
	g_assert_false(lf_living_group_get_body(caravan, 99, feet, NULL, NULL, NULL));

	/* --- an hour on it is four pixels away: far, no bodies --- */
	lf_living_advance(f->living, 3600.0);
	lf_living_update_near(f->living);
	g_assert_false(lf_living_group_is_near(caravan));
	g_assert_cmpuint(lf_living_group_get_body_count(caravan), ==, 0);

	/* --- a hostile band near stands as enemies; cut down, it is routed --- */
	entities = lf_session_get_entities(f->session);
	before = lf_entity_manager_get_count(entities);
	bandits = lf_living_spawn(f->living, LF_LIVING_GROUP_BANDITS, "Alpha", "Beta", &error);
	g_assert_no_error(error);
	lf_living_update_near(f->living);
	g_assert_true(lf_living_group_is_near(bandits));
	g_assert_cmpuint(lf_entity_manager_get_count(entities), ==, before + (guint)lf_living_group_get_members(bandits));
	for (i = before; i < lf_entity_manager_get_count(entities); i++)
		lf_entity_die(lf_entity_manager_get_entity(entities, i), NULL);
	lf_living_update_near(f->living);
	g_assert_cmpint(lf_living_group_get_state(bandits), ==, LF_LIVING_STATE_ROUTED);
	g_assert_cmpint(lf_living_group_get_members(bandits), ==, 0);
}

/* a band walked away from keeps its living members */
static void
test_near_survivors(
	RoadFixture   *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfLivingGroup *raiders;
	LfEntityManager *entities;
	gint members;
	guint before;

	(void)data;
	entities = lf_session_get_entities(f->session);
	before = lf_entity_manager_get_count(entities);
	raiders = lf_living_spawn(f->living, LF_LIVING_GROUP_RAIDERS, "Alpha", "Gamma", &error);
	g_assert_no_error(error);
	g_assert_cmpuint(f->announced, ==, 1);
	members = lf_living_group_get_members(raiders);
	lf_living_update_near(f->living);
	g_assert_cmpuint(lf_entity_manager_get_count(entities), ==, before + (guint)members);
	lf_entity_die(lf_entity_manager_get_entity(entities, before), NULL);
	lf_entity_die(lf_entity_manager_get_entity(entities, before + 1), NULL);
	/* they march on through the night, out of sight */
	lf_living_advance(f->living, 2.0 * 3600.0);
	lf_living_update_near(f->living);
	g_assert_false(lf_living_group_is_near(raiders));
	g_assert_cmpint(lf_living_group_get_members(raiders), ==, members - 2);
	g_assert_cmpuint(lf_entity_manager_get_count(entities), ==, before);
}

/* the caravan's shop, its purse, the activation and the refusals */
static void
test_trade(
	RoadFixture   *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfHookEvent) sold = NULL;
	g_autoptr(LfHookEvent) bought = NULL;
	LfActivationResult result;
	LfLivingGroup *caravan;
	LfLivingGroup *travellers;
	LfShop *shop;
	gfloat body[3];
	gfloat at[3];
	gint gold;

	(void)data;
	caravan = lf_living_spawn(f->living, LF_LIVING_GROUP_CARAVAN, "Alpha", "Gamma", &error);
	g_assert_no_error(error);
	shop = lf_living_get_caravan_shop(f->living, caravan, &error);
	g_assert_no_error(error);
	g_assert_nonnull(shop);
	g_assert_cmpint(lf_shop_get_building(shop)->key, ==,
	                LF_LIVING_CARAVAN_KEY_BASE + (gint)lf_living_group_get_id(caravan));
	g_assert_cmpint(lf_shop_get_building(shop)->building_type, ==, LF_BUILDING_TYPE_GENERAL_STORE);
	g_assert_true(lf_living_get_caravan_shop(f->living, caravan, NULL) == shop);

	/* --- its purse follows its trade --- */
	gold = lf_living_group_get_gold(caravan);
	sold = lf_hook_event_new(LF_HOOK_ITEM_SOLD);
	lf_hook_event_set_int(sold, "building-key", lf_shop_get_building(shop)->key);
	lf_hook_event_set_int(sold, "price", 50);
	(void)lf_hook_bus_emit(f->world.hooks, sold);
	g_assert_cmpint(lf_living_group_get_gold(caravan), ==, gold - 50);
	bought = lf_hook_event_new(LF_HOOK_ITEM_BOUGHT);
	lf_hook_event_set_int(bought, "building-key", lf_shop_get_building(shop)->key);
	lf_hook_event_set_int(bought, "price", 80);
	(void)lf_hook_bus_emit(f->world.hooks, bought);
	g_assert_cmpint(lf_living_group_get_gold(caravan), ==, gold + 30);

	/* --- the player speaks to the nearest of its people: the trade --- */
	lf_living_update_near(f->living);
	g_assert_true(lf_living_group_get_body(caravan, 0, body, NULL, NULL, NULL));
	at[0] = body[0];
	at[1] = body[1];
	at[2] = body[2] - 1.5f;   /* stands south of them (engine -Z) looking north */
	lf_session_teleport_player(f->session, at);
	lf_session_set_player_look(f->session, 0.0f, 0.0f);
	g_assert_true(lf_session_activate(f->session, &result, &error));
	g_assert_no_error(error);
	g_assert_cmpint(result.outcome, ==, LF_ACTIVATION_OUTCOME_CONSUMED);
	g_assert_cmpuint(f->trades, ==, 1);
	g_assert_cmpint(f->trade_key, ==, lf_shop_get_building(shop)->key);
	g_assert_false(f->goods);   /* a person: the merchant */

	/* --- the wagon's horse (the last body): the goods --- */
	g_assert_true(lf_living_group_get_body(caravan, lf_living_group_get_body_count(caravan) - 1, body, NULL, NULL,
	                                       NULL));
	at[0] = body[0] - 1.5f;   /* west of it, looking east */
	at[1] = body[1];
	at[2] = body[2];
	lf_session_teleport_player(f->session, at);
	lf_session_set_player_look(f->session, 90.0f, 0.0f);
	g_assert_true(lf_session_activate(f->session, &result, &error));
	g_assert_no_error(error);
	g_assert_cmpint(result.outcome, ==, LF_ACTIVATION_OUTCOME_CONSUMED);
	g_assert_cmpuint(f->trades, ==, 2);
	g_assert_true(f->goods);

	/* --- G2: the purse is the merchant's: it pays no more --- */
	g_assert_cmpint(lf_shop_get_purse(shop), ==, lf_living_group_get_gold(caravan));
	{
		g_autoptr(LfHookEvent) drain = NULL;

		drain = lf_hook_event_new(LF_HOOK_ITEM_SOLD);
		lf_hook_event_set_int(drain, "building-key", lf_shop_get_building(shop)->key);
		lf_hook_event_set_int(drain, "price", lf_living_group_get_gold(caravan));
		(void)lf_hook_bus_emit(f->world.hooks, drain);
		g_assert_cmpint(lf_living_group_get_gold(caravan), ==, 0);
		g_assert_true(lf_living_get_caravan_shop(f->living, caravan, NULL) == shop);
		g_assert_cmpint(lf_shop_get_purse(shop), ==, 0);
	}

	/* --- G2: travellers peddle with a small purse --- */
	travellers = lf_living_spawn(f->living, LF_LIVING_GROUP_TRAVELLER, "Beta", "Gamma", &error);
	g_assert_no_error(error);
	{
		LfShop *pack;

		pack = lf_living_get_caravan_shop(f->living, travellers, &error);
		g_assert_no_error(error);
		g_assert_nonnull(pack);
		g_assert_true(pack != shop);
		g_assert_cmpint(lf_shop_get_quality(pack), ==, 1);
		g_assert_cmpint(lf_shop_get_purse(pack), >=, 20);
		g_assert_cmpint(lf_shop_get_purse(pack), <=, 100);
		g_assert_cmpint(lf_shop_get_purse(pack), ==, lf_living_group_get_gold(travellers));
	}

	/* --- refusals: a caravan under attack does not trade --- */
	g_assert_true(lf_living_attack(f->living, caravan, &error));
	g_assert_no_error(error);
	g_assert_false(lf_living_request_trade(f->living, caravan, TRUE, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_assert_cmpuint(f->trades, ==, 2);
}

/* bandits: called off, fought far away, refused on the hostile */
static void
test_bandits(
	RoadFixture   *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfLivingGroup *caravan;
	LfLivingGroup *bandits;
	guint routed;
	guint won;
	guint i;

	(void)data;
	g_object_set(f->world.config, "living-bandit-chance", 0, NULL);
	caravan = lf_living_spawn(f->living, LF_LIVING_GROUP_CARAVAN, "Beta", "Gamma", &error);
	g_assert_no_error(error);

	/* a mod calls it off */
	f->call_off = TRUE;
	g_assert_false(lf_living_attack(f->living, caravan, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_cmpint(lf_living_group_get_state(caravan), ==, LF_LIVING_STATE_TRAVELLING);
	f->call_off = FALSE;

	/* far away (Beta is six pixels from the player): an abstract fight */
	g_assert_true(lf_living_attack(f->living, caravan, &error));
	g_assert_no_error(error);
	g_assert_false(lf_living_group_is_near(caravan));
	g_assert_cmpint(lf_living_group_get_state(caravan), ==, LF_LIVING_STATE_FIGHTING);
	g_assert_false(lf_living_attack(f->living, caravan, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	lf_living_advance(f->living, LF_LIVING_FIGHT_SECONDS + 600.0);
	g_assert_true(lf_living_group_get_state(caravan) == LF_LIVING_STATE_TRAVELLING ||
	              lf_living_group_get_state(caravan) == LF_LIVING_STATE_ROUTED);
	if (lf_living_group_get_state(caravan) == LF_LIVING_STATE_ROUTED)
		g_assert_cmpint(lf_living_group_get_gold(caravan), ==, 0);

	/* the hostile are not set upon */
	bandits = lf_living_spawn(f->living, LF_LIVING_GROUP_BANDITS, "Gamma", "Beta", &error);
	g_assert_no_error(error);
	g_assert_false(lf_living_attack(f->living, bandits, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);

	/* --- many fights: guards win more than they lose, and both happen --- */
	routed = 0;
	won = 0;
	for (i = 0; i < 60; i++) {
		LfLivingGroup *c;

		c = lf_living_spawn(f->living, LF_LIVING_GROUP_CARAVAN, "Beta", "Gamma", &error);
		g_assert_no_error(error);
		g_assert_true(lf_living_attack(f->living, c, &error));
		g_assert_no_error(error);
	}
	lf_living_advance(f->living, LF_LIVING_FIGHT_SECONDS + 1.0);
	for (i = 0; i < lf_living_get_groups(f->living)->len; i++) {
		LfLivingGroup *c;

		c = (LfLivingGroup *)g_ptr_array_index(lf_living_get_groups(f->living), i);
		if (lf_living_group_get_kind(c) != LF_LIVING_GROUP_CARAVAN || c == caravan)
			continue;
		if (lf_living_group_get_state(c) == LF_LIVING_STATE_ROUTED)
			routed++;
		else if (lf_living_group_get_state(c) == LF_LIVING_STATE_TRAVELLING)
			won++;
	}
	g_assert_cmpuint(routed + won, ==, 60);
	g_assert_cmpuint(routed, >, 0);
	g_assert_cmpuint(won, >, 0);

	/* --- the day's chance on the open road: with 100 % some are set upon --- */
	g_object_set(f->world.config, "living-bandit-chance", 100, NULL);
	for (i = 0; i < 10; i++)
		(void)lf_living_spawn(f->living, LF_LIVING_GROUP_TRAVELLER, "Beta", "Gamma", NULL);
	lf_living_advance(f->living, 3.0 * 3600.0);
	g_assert_cmpuint(lf_living_get_groups(f->living)->len, >, 0);
}

/* raids: scheduled by the interval, announced, defended, plundering */
static void
test_raids(
	RoadFixture   *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfLivingGroup *raid;
	GPtrArray *groups;
	guint hours;
	guint i;

	(void)data;
	/* named: an unknown town is refused */
	g_assert_null(lf_living_schedule_raid(f->living, "Nowhere", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);

	/* --- the defenders' seam: a strong watch repels it --- */
	raid = lf_living_schedule_raid(f->living, "Alpha", &error);
	g_assert_no_error(error);
	g_assert_nonnull(raid);
	g_assert_cmpint(lf_living_group_get_kind(raid), ==, LF_LIVING_GROUP_RAIDERS);
	g_assert_cmpstr(lf_living_group_get_destination(raid), ==, "Alpha");
	g_assert_cmpuint(f->announced, ==, 1);
	g_assert_true(lf_living_raid_add_defenders(f->living, raid, 1000));
	g_assert_cmpint(lf_living_group_get_defenders(raid), ==, 1000);
	g_assert_cmpint(lf_living_get_town_defence(LF_LOCATION_TYPE_TOWN_CITY), ==, 40);
	g_assert_cmpint(lf_living_get_town_defence(LF_LOCATION_TYPE_TOWN_VILLAGE), ==, 10);
	/* raiders march day and night until they get there */
	for (hours = 0; hours < 60 && lf_living_group_get_raid_outcome(raid) == LF_RAID_OUTCOME_PENDING; hours++)
		lf_living_advance(f->living, 3600.0);
	g_assert_cmpint(lf_living_group_get_raid_outcome(raid), ==, LF_RAID_OUTCOME_REPELLED);
	g_assert_cmpuint(f->ended, ==, 1);
	g_assert_cmpstr(f->outcome, ==, "repelled");
	g_assert_false(lf_living_is_town_plundered(f->living, "Alpha"));
	g_assert_false(lf_living_raid_add_defenders(f->living, raid, 5));

	/* --- the M13 integration's seam: with ai.town-watch the town watch
	 * (U12.4) adds its roster to every raid's defenders --- */
	{
		gint without;

		raid = lf_living_schedule_raid(f->living, "Gamma", &error);
		g_assert_no_error(error);
		for (hours = 0; hours < 60 && lf_living_group_get_raid_outcome(raid) == LF_RAID_OUTCOME_PENDING; hours++)
			lf_living_advance(f->living, 3600.0);
		g_assert_cmpint(lf_living_group_get_raid_outcome(raid), !=, LF_RAID_OUTCOME_PENDING);
		without = f->ended_defenders;
		g_assert_cmpint(without, >, 0);
		g_object_set(f->world.config, "ai-town-watch", TRUE, NULL);
		raid = lf_living_schedule_raid(f->living, "Gamma", &error);
		g_assert_no_error(error);
		for (hours = 0; hours < 60 && lf_living_group_get_raid_outcome(raid) == LF_RAID_OUTCOME_PENDING; hours++)
			lf_living_advance(f->living, 3600.0);
		g_assert_cmpint(f->ended_defenders, ==, without + LF_TOWN_WATCH_ROSTER * LF_TOWN_WATCH_RAID_STRENGTH);
		g_object_set(f->world.config, "ai-town-watch", FALSE, NULL);
	}

	/* --- a hook leaves no defenders: the town is plundered --- */
	f->defenders = 0;
	raid = lf_living_schedule_raid(f->living, "Beta", &error);
	g_assert_no_error(error);
	for (hours = 0; hours < 60 && lf_living_group_get_raid_outcome(raid) == LF_RAID_OUTCOME_PENDING; hours++)
		lf_living_advance(f->living, 3600.0);
	g_assert_cmpint(lf_living_group_get_raid_outcome(raid), ==, LF_RAID_OUTCOME_PLUNDERED);
	g_assert_cmpstr(f->outcome, ==, "plundered");
	g_assert_true(lf_living_is_town_plundered(f->living, "beta"));
	lf_living_advance(f->living, (gdouble)LF_LIVING_PLUNDER_DAYS * 86400.0 + 3600.0);
	g_assert_false(lf_living_is_town_plundered(f->living, "Beta"));
	f->defenders = -1;

	/* --- the schedule: off, nothing; on, a raid within the interval --- */
	g_assert_cmpuint(lf_living_get_next_raid(f->living), ==, 0);
	g_object_set(f->world.config, "living-raids", TRUE, "living-raid-interval", 2, NULL);
	f->announced = 0;
	lf_living_advance(f->living, 600.0);
	g_assert_cmpuint(lf_living_get_next_raid(f->living), >, 0);
	lf_living_advance(f->living, 3.5 * 86400.0);
	g_assert_cmpuint(f->announced, >=, 1);
	groups = lf_living_get_groups(f->living);
	for (i = 0; i < groups->len; i++) {
		LfLivingGroup *group;

		group = (LfLivingGroup *)g_ptr_array_index(groups, i);
		if (lf_living_group_get_kind(group) == LF_LIVING_GROUP_RAIDERS)
			g_assert_true(g_strcmp0(lf_living_group_get_origin(group), lf_living_group_get_destination(group)) != 0);
	}
}

/* the state's round trip, the refusals, the save game's section */
static void
test_save(
	RoadFixture   *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GVariant) again = NULL;
	g_autoptr(GVariant) wrong = NULL;
	g_autoptr(GVariant) bad = NULL;
	LfLivingGroup *caravan;
	LfLivingGroup *raid;
	LfLivingGroup *copy;
	gdouble travelled;
	gint members;
	gint gold;
	guint caravan_id;
	guint raid_id;

	(void)data;
	caravan = lf_living_spawn(f->living, LF_LIVING_GROUP_CARAVAN, "Alpha", "Gamma", &error);
	g_assert_no_error(error);
	caravan_id = lf_living_group_get_id(caravan);
	f->defenders = 0;
	raid = lf_living_schedule_raid(f->living, "Beta", &error);
	g_assert_no_error(error);
	raid_id = lf_living_group_get_id(raid);
	g_assert_true(lf_living_raid_add_defenders(f->living, raid, 3));
	/* half an hour: the raiders (an hour from Beta) are still on their way */
	lf_living_advance(f->living, 1800.0);
	travelled = lf_living_group_get_travelled(caravan);
	members = lf_living_group_get_members(caravan);
	gold = lf_living_group_get_gold(caravan);
	g_assert_cmpfloat(travelled, >, 0.0);

	state = lf_living_save_state(f->living);
	g_variant_ref_sink(state);

	/* --- malformed: refused, nothing changes --- */
	wrong = g_variant_ref_sink(g_variant_new("(u)", 3u));
	g_assert_false(lf_living_restore_state(f->living, wrong, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	{
		GVariantBuilder groups;
		GVariantBuilder route;
		GVariantBuilder plunder;
		GVariantBuilder damage;

		g_variant_builder_init(&damage, G_VARIANT_TYPE("a(saiut)"));
		g_variant_builder_init(&route, G_VARIANT_TYPE("a(nny)"));
		g_variant_builder_add(&route, "(nny)", (gint16)100, (gint16)200, (guint8)0);
		g_variant_builder_init(&groups, G_VARIANT_TYPE("a(uuussddiiiiuiiiba(nny))"));
		g_variant_builder_add(&groups, "(uuussddiiiiuiiiba(nny))", 9u, 77u, 0u, "Alpha", "Beta", 0.0, 0.0, 2, 0, 0, 5,
		                      1u, 0, 0, 0, FALSE, &route);
		g_variant_builder_init(&plunder, G_VARIANT_TYPE("a(st)"));
		bad = g_variant_ref_sink(g_variant_new("(tt(ttu)dua(uuussddiiiiuiiiba(nny))a(st)a(saiut))", (guint64)1,
		                                       (guint64)0, (guint64)1, (guint64)2, 0u, 0.0, 10u, &groups, &plunder,
		                                       &damage));
	}
	g_assert_false(lf_living_restore_state(f->living, bad, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_true(lf_living_find_group(f->living, caravan_id) == caravan);

	/* --- cleared and restored: the same parties, routes and purse --- */
	lf_living_clear(f->living);
	g_assert_cmpuint(lf_living_get_groups(f->living)->len, ==, 0);
	g_assert_true(lf_living_restore_state(f->living, state, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_living_get_groups(f->living)->len, ==, 2);
	copy = lf_living_find_group(f->living, caravan_id);
	g_assert_nonnull(copy);
	g_assert_cmpint(lf_living_group_get_kind(copy), ==, LF_LIVING_GROUP_CARAVAN);
	g_assert_cmpstr(lf_living_group_get_origin(copy), ==, "Alpha");
	g_assert_cmpstr(lf_living_group_get_destination(copy), ==, "Gamma");
	g_assert_cmpfloat_with_epsilon(lf_living_group_get_travelled(copy), travelled, 1e-6);
	g_assert_cmpint(lf_living_group_get_members(copy), ==, members);
	g_assert_cmpint(lf_living_group_get_gold(copy), ==, gold);
	g_assert_cmpuint(lf_road_route_get_length(lf_living_group_get_route(copy)), ==, 13);
	g_assert_cmpint(lf_road_route_get_point(lf_living_group_get_route(copy), 3, NULL, NULL), ==, LF_ROAD_KIND_ROAD);
	copy = lf_living_find_group(f->living, raid_id);
	g_assert_nonnull(copy);
	g_assert_cmpint(lf_living_group_get_defenders(copy), ==, 3);
	g_assert_cmpint(lf_living_group_get_raid_outcome(copy), ==, LF_RAID_OUTCOME_PENDING);
	again = lf_living_save_state(f->living);
	g_variant_ref_sink(again);
	g_assert_true(g_variant_equal(state, again));

	/* the next party gets a new id */
	caravan = lf_living_spawn(f->living, LF_LIVING_GROUP_TRAVELLER, "Gamma", "Alpha", &error);
	g_assert_no_error(error);
	g_assert_cmpuint(lf_living_group_get_id(caravan), >, MAX(caravan_id, raid_id));

	/* --- through the save game: write, empty, load --- */
	{
		g_autoptr(GError) save_error = NULL;
		LfSaveGame *save;

		save = lf_session_get_save_game(f->session);
		g_assert_true(lf_save_game_save(save, "living-test", LF_SAVE_KIND_MANUAL, "living", &save_error));
		g_assert_no_error(save_error);
		lf_living_clear(f->living);
		g_assert_true(lf_save_game_load(save, "living-test", &save_error));
		g_assert_no_error(save_error);
		g_assert_cmpuint(lf_living_get_groups(f->living)->len, ==, 3);
		g_assert_nonnull(lf_living_find_group(f->living, raid_id));
	}
}

/*
 * the damage of raids (M13 gaps): a plundering raid wrecks buildings of
 * the town (their doors stay shut, and a second grab at the door pays
 * for the repairs), kills townspeople (the streets hold fewer), and
 * the town mends itself; all of it saved
 */
static void
test_town_damage(
	RoadFixture   *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GVariant) again = NULL;
	LfLivingGroup *raid;
	LfBuildingDirectory *directory;
	LfWorldTime *clock;
	LfEntity *player;
	gint *keys;
	guint n;
	guint wrecked;
	guint hours;
	gint gold;

	(void)data;
	player = LF_ENTITY(lf_session_get_player(f->session));
	clock = lf_session_get_world_time(f->session);
	directory = lf_session_get_buildings(f->session);
	g_object_set(f->world.config, "living-repair-days", 2, NULL);
	/* the living world knows the fixture's town by its real name, which is also the player's location */
	lf_living_add_town(f->living, LF_TS_TOWN_NAME, LF_TS_TOWN_X, LF_TS_TOWN_Y, LF_LOCATION_TYPE_TOWN_CITY);

	/* --- nothing wrecked: a plain town --- */
	g_assert_cmpuint(lf_living_get_casualties(f->living, LF_TS_TOWN_NAME), ==, 0);
	g_assert_null(lf_living_get_wrecked_buildings(f->living, LF_TS_TOWN_NAME, &n));
	g_assert_cmpuint(n, ==, 0);
	g_assert_cmpint(lf_living_get_repair_cost(f->living, LF_TS_TOWN_NAME), ==, 0);
	g_assert_cmpuint(lf_living_damage_town(f->living, "Nowhere", 2, 2), ==, 0);

	/* --- a raid that plunders (no defenders), with damage off, then on --- */
	f->defenders = 0;
	g_object_set(f->world.config, "living-raid-damage", FALSE, NULL);
	raid = lf_living_schedule_raid(f->living, LF_TS_TOWN_NAME, &error);
	g_assert_no_error(error);
	for (hours = 0; hours < 60 && lf_living_group_get_raid_outcome(raid) == LF_RAID_OUTCOME_PENDING; hours++)
		lf_living_advance(f->living, 3600.0);
	g_assert_cmpint(lf_living_group_get_raid_outcome(raid), ==, LF_RAID_OUTCOME_PLUNDERED);
	g_assert_cmpuint(lf_living_get_casualties(f->living, LF_TS_TOWN_NAME), ==, 0);
	g_object_set(f->world.config, "living-raid-damage", TRUE, NULL);
	raid = lf_living_schedule_raid(f->living, LF_TS_TOWN_NAME, &error);
	g_assert_no_error(error);
	for (hours = 0; hours < 60 && lf_living_group_get_raid_outcome(raid) == LF_RAID_OUTCOME_PENDING; hours++)
		lf_living_advance(f->living, 3600.0);
	g_assert_cmpint(lf_living_group_get_raid_outcome(raid), ==, LF_RAID_OUTCOME_PLUNDERED);
	f->defenders = -1;
	keys = lf_living_get_wrecked_buildings(f->living, "sentinel docks", &n);
	g_assert_cmpuint(n, >=, 1);
	wrecked = n;
	g_assert_cmpuint(lf_living_get_casualties(f->living, LF_TS_TOWN_NAME), >, 0);
	g_assert_cmpint(lf_living_get_repair_cost(f->living, LF_TS_TOWN_NAME), ==, (gint)wrecked * LF_LIVING_REPAIR_COST);
	g_assert_true(lf_living_is_building_wrecked(f->living, LF_TS_TOWN_NAME, keys[0]));
	g_assert_false(lf_living_is_building_wrecked(f->living, "Beta", keys[0]));
	g_assert_false(lf_living_is_building_wrecked(f->living, LF_TS_TOWN_NAME, -77));
	/* a building the player's estate holds would be spared: none here */

	/* --- the doors of a wrecked building are shut, the others are as before --- */
	g_assert_nonnull(directory);
	{
		const gint tavern = lf_building_directory_make_key(0, 0, 1);
		guint tries;

		/* the taverns are never locked by day: a wrecked one is (more raids until record 1 of block 0 fell) */
		g_assert_false(lf_living_is_building_wrecked(f->living, LF_TS_TOWN_NAME, 65537) &&
		               !lf_building_directory_is_door_locked(directory, f->world.hooks, 65537, clock));
		for (tries = 0; tries < 30 && !lf_living_is_building_wrecked(f->living, LF_TS_TOWN_NAME, tavern); tries++)
			(void)lf_living_damage_town(f->living, LF_TS_TOWN_NAME, 6, 0);
		g_assert_true(lf_living_is_building_wrecked(f->living, LF_TS_TOWN_NAME, tavern));
		g_assert_true(lf_building_directory_is_door_locked(directory, f->world.hooks, tavern, clock));
		/* a tavern that still stands is open */
		if (!lf_living_is_building_wrecked(f->living, LF_TS_TOWN_NAME, 65537))
			g_assert_false(lf_building_directory_is_door_locked(directory, f->world.hooks, 65537, clock));
		g_free(keys);
		keys = lf_living_get_wrecked_buildings(f->living, LF_TS_TOWN_NAME, &n);
		wrecked = n;
		g_assert_true(keys[0] != -1);
	}

	/* --- the streets hold fewer: the casualties come off the allowance --- */
	{
		guint lost;
		guint allowance;

		lost = lf_living_get_casualties(f->living, LF_TS_TOWN_NAME);
		allowance = lf_living_street_allowance(f->session, 40, TRUE);
		g_assert_cmpuint(allowance, ==, MAX(40u - lost, 10u));
	}

	/* --- grabbing the wrecked door: the price, then (a second grab) the payment --- */
	{
		g_autoptr(LfHookEvent) first = NULL;
		g_autoptr(LfHookEvent) second = NULL;
		g_autoptr(LfHookEvent) third = NULL;
		guint bx;
		guint by;
		guint record;

		lf_building_directory_split_key(keys[0], &bx, &by, &record);
		lf_entity_set_gold(player, 1000);
		gold = lf_entity_get_gold(player);
		first = lf_hook_event_new(LF_HOOK_ACTIVATE);
		lf_hook_event_set_string(first, "mode", "grab");
		lf_hook_event_set_boolean(first, "hit", TRUE);
		lf_hook_event_set_string(first, "object-kind", "static-door");
		lf_hook_event_set_int(first, "block-x", bx);
		lf_hook_event_set_int(first, "block-y", by);
		lf_hook_event_set_int(first, "record", record);
		g_assert_true(lf_hook_bus_emit(f->world.hooks, first));
		g_assert_cmpint(lf_entity_get_gold(player), ==, gold);
		g_assert_true(lf_living_is_building_wrecked(f->living, LF_TS_TOWN_NAME, keys[0]));
		second = lf_hook_event_new(LF_HOOK_ACTIVATE);
		lf_hook_event_set_string(second, "mode", "grab");
		lf_hook_event_set_boolean(second, "hit", TRUE);
		lf_hook_event_set_string(second, "object-kind", "static-door");
		lf_hook_event_set_int(second, "block-x", bx);
		lf_hook_event_set_int(second, "block-y", by);
		lf_hook_event_set_int(second, "record", record);
		g_assert_true(lf_hook_bus_emit(f->world.hooks, second));
		g_assert_cmpint(lf_entity_get_gold(player), ==, gold - LF_LIVING_REPAIR_COST);
		g_assert_false(lf_living_is_building_wrecked(f->living, LF_TS_TOWN_NAME, keys[0]));
		g_assert_false(lf_building_directory_is_door_locked(directory, f->world.hooks, keys[0], clock) &&
		               lf_living_is_building_wrecked(f->living, LF_TS_TOWN_NAME, keys[0]));
		/* a whole building's door is nobody's business */
		third = lf_hook_event_new(LF_HOOK_ACTIVATE);
		lf_hook_event_set_string(third, "mode", "grab");
		lf_hook_event_set_boolean(third, "hit", TRUE);
		lf_hook_event_set_string(third, "object-kind", "static-door");
		lf_hook_event_set_int(third, "block-x", bx);
		lf_hook_event_set_int(third, "block-y", by);
		lf_hook_event_set_int(third, "record", record);
		g_assert_false(lf_hook_bus_emit(f->world.hooks, third));
	}
	g_free(keys);
	keys = lf_living_get_wrecked_buildings(f->living, LF_TS_TOWN_NAME, &n);
	g_assert_cmpuint(keys == NULL ? 0u : n, ==, wrecked - 1);
	g_clear_pointer(&keys, g_free);

	/* --- repairs need gold: none, then as much as there is --- */
	if (wrecked - 1 > 0) {
		lf_entity_set_gold(player, LF_LIVING_REPAIR_COST - 1);
		g_assert_cmpuint(lf_living_repair_town(f->living, LF_TS_TOWN_NAME, &error), ==, 0);
		g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
		g_clear_error(&error);
	}

	/* --- the save state keeps it --- */
	state = g_variant_ref_sink(lf_living_save_state(f->living));
	lf_living_clear(f->living);
	g_assert_cmpuint(lf_living_get_casualties(f->living, LF_TS_TOWN_NAME), ==, 0);
	g_assert_true(lf_living_restore_state(f->living, state, &error));
	g_assert_no_error(error);
	again = g_variant_ref_sink(lf_living_save_state(f->living));
	g_assert_true(g_variant_equal(state, again));
	g_assert_cmpuint(lf_living_get_casualties(f->living, LF_TS_TOWN_NAME), >, 0);

	/* --- the town mends: a building (and a place for the dead) every 2 days --- */
	{
		guint before_wrecked;
		guint before_lost;
		guint after;

		keys = lf_living_get_wrecked_buildings(f->living, LF_TS_TOWN_NAME, &before_wrecked);
		before_lost = lf_living_get_casualties(f->living, LF_TS_TOWN_NAME);
		g_free(keys);
		lf_living_advance(f->living, 2.0 * 86400.0 + 3600.0);
		keys = lf_living_get_wrecked_buildings(f->living, LF_TS_TOWN_NAME, &after);
		g_free(keys);
		g_assert_cmpuint(after, ==, before_wrecked > 0 ? before_wrecked - 1 : 0u);
		g_assert_cmpuint(lf_living_get_casualties(f->living, LF_TS_TOWN_NAME), ==, before_lost > 0 ? before_lost - 1 : 0u);
		/* long enough and the town is whole again */
		lf_living_advance(f->living, 60.0 * 86400.0);
		g_assert_cmpuint(lf_living_get_casualties(f->living, LF_TS_TOWN_NAME), ==, 0);
		g_assert_null(lf_living_get_wrecked_buildings(f->living, LF_TS_TOWN_NAME, &n));
		g_assert_cmpuint(lf_living_street_allowance(f->session, 40, TRUE), ==, 40);
	}

	/* --- paying for the whole town at once --- */
	g_assert_cmpuint(lf_living_damage_town(f->living, LF_TS_TOWN_NAME, 3, 2), >=, 1);
	keys = lf_living_get_wrecked_buildings(f->living, LF_TS_TOWN_NAME, &n);
	g_free(keys);
	lf_entity_set_gold(player, 5000);
	g_assert_cmpuint(lf_living_repair_town(f->living, LF_TS_TOWN_NAME, &error), ==, n);
	g_assert_no_error(error);
	g_assert_cmpint(lf_entity_get_gold(player), ==, 5000 - (gint)n * LF_LIVING_REPAIR_COST);
	g_assert_cmpuint(lf_living_repair_town(f->living, LF_TS_TOWN_NAME, &error), ==, 0);
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);

	/* --- through the save game --- */
	{
		LfSaveGame *save;

		g_assert_cmpuint(lf_living_damage_town(f->living, LF_TS_TOWN_NAME, 2, 3), >=, 1);
		save = lf_session_get_save_game(f->session);
		g_assert_cmpuint(lf_save_game_get_section_version(save, LF_LIVING_SAVE_SECTION), ==, 2);
		g_assert_true(lf_save_game_save(save, "damage", LF_SAVE_KIND_MANUAL, "damage", &error));
		g_assert_no_error(error);
		lf_living_clear(f->living);
		g_assert_true(lf_save_game_load(save, "damage", &error));
		g_assert_no_error(error);
		g_assert_cmpuint(lf_living_get_casualties(f->living, LF_TS_TOWN_NAME), ==, 3);
	}
}

/* lf.living from Lua */
static void
test_lua(
	RoadFixture   *f,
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
		"assert(lf.living.enabled() == false)\n"
		"assert(lf.living.enabled('schedules') == false)\n"
		"assert(not pcall(lf.living.enabled, 'dragons'))\n"
		"assert(lf.living.activity('shopkeeper', 10, 0, 9, 18) == 'work')\n"
		"assert(lf.living.activity('shopkeeper', 2, 0, 9, 18) == 'sleep')\n"
		"assert(lf.living.activity('innkeeper', 4) == 'work')\n"
		"assert(not pcall(lf.living.activity, 'dragon', 4))\n"
		"assert(lf.living.presence('sleep', 'commoner', 18) == 'asleep')\n"
		"assert(lf.living.street_share(12) == 1)\n"
		"assert(lf.living.patrons(20, 5) >= 3)\n"
		"assert(lf.living.towns() == 3)\n"
		"assert(lf.living.add_town('Delta', 118, 200, 'town-village') == true)\n"
		"assert(lf.living.towns() == 4)\n"
		"assert(not pcall(lf.living.add_town, 'Off', 5000, 1))\n"
		"local id = lf.living.spawn('caravan', 'Alpha', 'Gamma')\n"
		"assert(type(id) == 'number')\n"
		"assert(type(lf.living.spawn('caravan', 'Alpha', 'Nowhere')) == 'string')\n"
		"assert(lf.living.count() == 1 and lf.living.count('caravan') == 1)\n"
		"assert(lf.living.groups() == tostring(id))\n"
		"assert(string.match(lf.living.group(id), '^caravan,travelling,Alpha,Gamma,100,200,'))\n"
		"assert(lf.living.group(999) == nil)\n"
		"assert(lf.living.length(id) > 9800)\n"
		"assert(lf.living.update() == 1)\n"
		"assert(lf.living.bodies(id) > 3)\n"
		"assert(string.match(lf.living.body(id, 0), '^%-?[%d.]+,%-?[%d.]+,%-?[%d.]+$'))\n"
		"assert(lf.living.body(id, 99) == nil)\n"
		"assert(lf.living.trade(id) == true)\n"
		"assert(lf.living.trade(id, true) == true)\n"
		"assert(lf.living.advance(1) == true)\n"
		"assert(lf.living.travelled(id) > 3000)\n"
		"assert(lf.living.attack(id) == true)\n"
		"assert(type(lf.living.attack(id)) == 'string')\n"
		"local raid = lf.living.raid('Alpha')\n"
		"assert(type(raid) == 'number')\n"
		"assert(lf.living.outcome(raid) == 'pending')\n"
		"assert(lf.living.defend(raid, 500) == true)\n"
		"assert(lf.living.plundered('Alpha') == false)\n"
		"assert(lf.living.next_raid() == 0)\n"
		"assert(lf.living.remove(id) == true)\n"
		"assert(lf.living.remove(id) == false)\n"
		"ok = true\n";

	(void)data;
	if (!lrg_scripting_manager_is_available(lrg_scripting_manager_get_default(), LRG_SCRIPT_LANGUAGE_LUA)) {
		g_test_skip("the lua scripting backend is not built into libregnum");
		return;
	}
	dir = g_build_filename(g_get_user_data_dir(), "scripts", NULL);
	g_assert_cmpint(g_mkdir_with_parents(dir, 0700), ==, 0);
	path = g_build_filename(dir, "living.lua", NULL);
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
	g_assert_cmpuint(f->trades, ==, 2);
	g_assert_true(f->goods);
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/living/day-plan", test_day_plan);
	g_test_add_func("/living/schedules/store", test_schedules_store);
	g_test_add_func("/living/schedules/sleep", test_schedules_sleep);
	g_test_add_func("/living/schedules/tavern", test_schedules_tavern);
	g_test_add_func("/living/schedules/streets", test_schedules_streets);
	g_test_add("/living/roads/advance", RoadFixture, NULL, road_setup, test_advance, road_teardown);
	g_test_add("/living/roads/spawning", RoadFixture, NULL, road_setup, test_spawning, road_teardown);
	g_test_add("/living/roads/near-far", RoadFixture, NULL, road_setup, test_near_far, road_teardown);
	g_test_add("/living/roads/survivors", RoadFixture, NULL, road_setup, test_near_survivors, road_teardown);
	g_test_add("/living/roads/trade", RoadFixture, NULL, road_setup, test_trade, road_teardown);
	g_test_add("/living/roads/bandits", RoadFixture, NULL, road_setup, test_bandits, road_teardown);
	g_test_add("/living/roads/raids", RoadFixture, NULL, road_setup, test_raids, road_teardown);
	g_test_add("/living/roads/save", RoadFixture, NULL, road_setup, test_save, road_teardown);
	g_test_add("/living/roads/damage", RoadFixture, NULL, road_setup, test_town_damage, road_teardown);
	g_test_add("/living/lua", RoadFixture, NULL, road_setup, test_lua, road_teardown);
	return g_test_run();
}
