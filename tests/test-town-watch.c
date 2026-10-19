/*
 * test-town-watch.c - the town watch fighting monsters in town (M12, U12.4)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hermetic: the session fixture's town "Sentinel Docks" (region 0) with
 * its townsfolk, a rat as the monster, ai.town-watch switched on per
 * test (off by default).
 *
 *   /town-watch/off            off by default: no call, no defenders
 *   /town-watch/call           a monster near the player draws two to
 *                              four friendly guards after the countdown;
 *                              the hook and the signal
 *   /town-watch/targets        defenders and monsters target each other
 *                              and trade blows through the enemy AI
 *   /town-watch/fallen         a fallen guard's place returns after an
 *                              hour; the roster limits the calls
 *   /town-watch/help           helping kill a monster raises the
 *                              region's reputation (a day's cap), never
 *                              a crime or an arrest
 *   /town-watch/crime          a crime makes the defenders the watch
 *   /town-watch/dismiss        quiet time and leaving the town send them
 *                              away
 *   /town-watch/save           the defender flag rides the enemy record
 *   /town-watch/script         lf.watch.* headless
 */

#include <librefall.h>

#include <math.h>
#include <string.h>

#include "entity/lf-npc-private.h"
#include "fixtures/lf-test-data.h"
#include "fixtures/lf-test-m3.h"
#include "fixtures/lf-test-m6.h"
#include "fixtures/lf-test-session.h"
#include "fixtures/lf-test-world.h"

#define TOWN_REGION (0)
#define ID_RAT      (0)

typedef struct {
	LfTsWorld    world;
	LfSession   *session;
	guint        hook_id;
	guint        hooked;      /* watch-called events */
	gint64       hook_guards;
	gint64       hook_monster;
	gint64       hook_wave;
	guint        called;      /* LfTownWatch::called */
	guint        helped;      /* LfTownWatch::helped */
	gint         helped_delta;
} Fixture;

static gfloat
distance3(
	const gfloat *a,
	const gfloat *b
){
	return sqrtf((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) +
	             (a[2] - b[2]) * (a[2] - b[2]));
}

static LfTownWatch *
watch(Fixture *f)
{
	return lf_town_watch_get_for_session(f->session);
}

static LfEntity *
player(Fixture *f)
{
	return LF_ENTITY(lf_session_get_player(f->session));
}

static LfEntityManager *
entities(Fixture *f)
{
	return lf_session_get_entities(f->session);
}

static gboolean
on_called_hook(
	LfHookEvent *event,
	gpointer     user_data
){
	Fixture *f;

	f = (Fixture *)user_data;
	f->hooked++;
	f->hook_guards = lf_hook_event_get_int(event, "guards", -1);
	f->hook_monster = lf_hook_event_get_int(event, "monster-load-id", -1);
	f->hook_wave = lf_hook_event_get_int(event, "wave", -1);
	g_assert_cmpint(lf_hook_event_get_int(event, "region", -2), ==, TOWN_REGION);
	return FALSE;
}

static void
on_called(
	LfTownWatch *self,
	LfEntity    *monster,
	guint        count,
	gpointer     user_data
){
	(void)self;
	g_assert_true(LF_IS_ENEMY(monster));
	g_assert_cmpuint(count, >=, 1);
	((Fixture *)user_data)->called++;
}

static void
on_helped(
	LfTownWatch *self,
	gint         region,
	gint         delta,
	gpointer     user_data
){
	Fixture *f;

	(void)self;
	f = (Fixture *)user_data;
	g_assert_cmpint(region, ==, TOWN_REGION);
	f->helped++;
	f->helped_delta += delta;
}

/* outside in the fixture's town with its townsfolk placed */
static void
go_to_town(Fixture *f)
{
	g_autoptr(GError) error = NULL;
	LfWorld *world;
	LfArrivalPoint arrival;

	world = lf_session_get_world(f->session);
	g_assert_true(lf_world_teleport_map_pixel(world, LF_TS_TOWN_X, LF_TS_TOWN_Y,
	                                          LF_ARRIVAL_ORIGIN, &error));
	g_assert_no_error(error);
	g_assert_true(lf_world_get_arrival(world, &arrival));
	lf_session_teleport_player(f->session, arrival.position);
	lf_world_update(world, arrival.position, 0.0, NULL);
	lf_crime_system_attach(lf_session_get_crime(f->session), f->session);
	lf_npc_manager_place(lf_session_get_npcs(f->session), f->session);
	g_assert_true(lf_crime_is_player_in_town(f->session, TRUE, TRUE));
}

static void
enable(Fixture *f)
{
	g_object_set(lf_session_get_config(f->session), "ai-town-watch", TRUE, NULL);
}

/* a rat @distance metres from the player along x */
static LfEntity *
spawn_rat(
	Fixture *f,
	gfloat   distance
){
	g_autoptr(GError) error = NULL;
	LfEnemy *rat;
	gfloat feet[3];

	lf_session_get_player_position(f->session, feet);
	feet[0] += distance;
	rat = lf_entity_manager_spawn_enemy(entities(f), ID_RAT, feet, &error);
	g_assert_no_error(error);
	g_assert_nonnull(rat);
	g_assert_true(lf_enemy_is_hostile(rat));
	return LF_ENTITY(rat);
}

/* the defenders of the active space */
static GPtrArray *
defenders(Fixture *f)
{
	GPtrArray *out;
	guint i;

	out = g_ptr_array_new();
	for (i = 0; i < lf_entity_manager_get_count(entities(f)); i++) {
		LfEntity *e;

		e = lf_entity_manager_get_entity(entities(f), i);
		if (LF_IS_ENEMY(e) && !lf_entity_is_dead(e) && lf_enemy_is_defender(LF_ENEMY(e)))
			g_ptr_array_add(out, e);
	}
	return out;
}

/* the update with the countdown run out */
static void
answer(Fixture *f)
{
	lf_town_watch_update(watch(f), 0.1);
	lf_town_watch_update(watch(f), 11.0);
}

static void
fixture_setup(
	Fixture       *f,
	gconstpointer  data
){
	(void)data;
	memset(f, 0, sizeof(*f));
	lf_ts_world_setup(&f->world);
	lf_tm_add_m3_data(f->world.arena2);
	lf_tm6_add_m6_data(f->world.arena2);
	lf_tm6_add_people_data(f->world.arena2);
	g_object_set(f->world.config, "debug-seed", 4242, NULL);
	f->session = lf_ts_world_new_session(&f->world);
	g_assert_nonnull(watch(f));
	f->hook_id = lf_hook_bus_connect(f->world.hooks, LF_HOOK_WATCH_CALLED, on_called_hook, f,
	                                 NULL, LF_HOOK_PRIORITY_LATE);
	g_signal_connect(watch(f), "called", G_CALLBACK(on_called), f);
	g_signal_connect(watch(f), "helped", G_CALLBACK(on_helped), f);
}

static void
fixture_teardown(
	Fixture       *f,
	gconstpointer  data
){
	(void)data;
	lf_hook_bus_disconnect(f->world.hooks, f->hook_id);
	g_clear_object(&f->session);
	lf_ts_world_teardown(&f->world);
}

/* ------------------------------------------------------------------ */

static void
test_off(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	gboolean on;
	LfEntity *rat;

	(void)data;
	g_object_get(lf_session_get_config(f->session), "ai-town-watch", &on, NULL);
	g_assert_false(on);
	g_assert_false(lf_town_watch_is_enabled(watch(f)));
	go_to_town(f);
	rat = spawn_rat(f, 8.0f);
	answer(f);
	answer(f);
	g_assert_cmpuint(lf_town_watch_get_defender_count(watch(f)), ==, 0);
	g_assert_cmpuint(lf_town_watch_call(watch(f), rat, &error), ==, 0);
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_assert_cmpuint(f->hooked, ==, 0);
}

static void
test_call(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GPtrArray) guards = NULL;
	g_autoptr(GError) error = NULL;
	LfEntity *rat;
	LfEntity *far_rat;
	gfloat at[3];
	guint i;

	(void)data;
	enable(f);
	go_to_town(f);

	/* --- a monster beyond the call radius raises nothing --- */
	far_rat = spawn_rat(f, LF_TOWN_WATCH_CALL_RADIUS + 40.0f);
	g_assert_true(lf_town_watch_is_threat(watch(f), far_rat));
	answer(f);
	g_assert_cmpuint(lf_town_watch_get_defender_count(watch(f)), ==, 0);
	lf_entity_manager_remove(entities(f), far_rat);

	/* --- the player's allies and the watch are no threats --- */
	{
		g_autoptr(GError) local = NULL;
		LfEntity *ally;

		ally = spawn_rat(f, 4.0f);
		lf_entity_set_team(ally, LF_MOBILE_TEAM_PLAYER_ALLY);
		g_assert_false(lf_town_watch_is_threat(watch(f), ally));
		g_assert_cmpuint(lf_town_watch_call(watch(f), ally, &local), ==, 0);
		g_assert_error(local, LF_ERROR, LF_ERROR_NOT_ALLOWED);
		lf_entity_manager_remove(entities(f), ally);
	}

	/* --- a rat near the player: the countdown, then the guards --- */
	rat = spawn_rat(f, 8.0f);
	lf_town_watch_update(watch(f), 0.1);
	lf_town_watch_update(watch(f), 0.1);
	g_assert_cmpuint(lf_town_watch_get_defender_count(watch(f)), ==, 0);
	lf_town_watch_update(watch(f), 11.0);
	guards = defenders(f);
	g_assert_cmpuint(guards->len, >=, 2);
	g_assert_cmpuint(guards->len, <=, 4);
	g_assert_cmpuint(f->hooked, ==, 1);
	g_assert_cmpuint(f->called, ==, 1);
	g_assert_cmpint(f->hook_guards, ==, (gint64)guards->len);
	g_assert_cmpint(f->hook_monster, ==, (gint64)lf_entity_get_load_id(rat));
	g_assert_cmpint(f->hook_wave, ==, 1);
	g_assert_cmpuint(lf_town_watch_get_call_count(watch(f)), ==, 1);
	g_assert_cmpuint(lf_town_watch_get_available(watch(f)), ==, LF_TOWN_WATCH_ROSTER - guards->len);

	/* every defender: the city watch, friendly, after the rat, nearby */
	lf_entity_get_position(rat, at);
	for (i = 0; i < guards->len; i++) {
		LfEnemy *guard;
		gfloat feet[3];

		guard = LF_ENEMY(g_ptr_array_index(guards, i));
		g_assert_cmpint(lf_enemy_get_mobile_id(guard), ==, LF_NPC_CITY_WATCH_MOBILE_ID);
		g_assert_cmpint(lf_entity_get_team(LF_ENTITY(guard)), ==, LF_MOBILE_TEAM_CITY_WATCH);
		g_assert_false(lf_enemy_is_hostile(guard));
		g_assert_true(lf_enemy_ai_get_target(lf_enemy_get_ai(guard)) == rat);
		lf_entity_get_position(LF_ENTITY(guard), feet);
		g_assert_cmpfloat(distance3(feet, at), <=, LF_TOWN_WATCH_CALL_RADIUS + 1.0f);
	}

	/* --- defenders out: no second call while they fight --- */
	answer(f);
	g_assert_cmpuint(f->hooked, ==, 1);

	/* --- the watch's cap: a direct call adds at most up to four out --- */
	(void)lf_town_watch_call(watch(f), rat, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(lf_town_watch_get_defender_count(watch(f)), <=, LF_TOWN_WATCH_MAX_DEFENDERS);
}

static void
test_targets(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GPtrArray) guards = NULL;
	LfEntity *rat;
	LfEntity *guard;
	gfloat feet[3];
	gint rat_health;
	gint guard_health;
	gboolean rat_on_guard;
	guint i;

	(void)data;
	enable(f);
	go_to_town(f);
	rat = spawn_rat(f, 20.0f);
	answer(f);
	guards = defenders(f);
	g_assert_cmpuint(guards->len, >=, 1);
	guard = LF_ENTITY(g_ptr_array_index(guards, 0));

	/* the rule both ways, and never for the player's side */
	g_assert_true(lf_enemy_is_watch_foe(LF_ENEMY(guard), LF_ENEMY(rat)));
	g_assert_true(lf_enemy_is_watch_foe(LF_ENEMY(rat), LF_ENEMY(guard)));
	if (guards->len > 1)
		g_assert_false(lf_enemy_is_watch_foe(LF_ENEMY(guard),
		                                     LF_ENEMY(g_ptr_array_index(guards, 1))));

	/* the fight: everyone but this guard leaves, the guard stands by the
	 * rat 20 m from the player, and the enemy AI runs */
	for (i = 1; i < guards->len; i++)
		lf_entity_manager_remove(entities(f), LF_ENTITY(g_ptr_array_index(guards, i)));
	lf_entity_get_position(rat, feet);
	feet[2] += 1.2f;
	lf_entity_set_position(guard, feet);
	lf_entity_set_max_health(rat, 1000);
	lf_entity_set_health(rat, 1000);
	lf_entity_set_max_health(guard, 1000);
	lf_entity_set_health(guard, 1000);
	rat_health = lf_entity_get_health(rat);
	guard_health = lf_entity_get_health(guard);
	rat_on_guard = FALSE;
	for (i = 0; i < 60 * 30; i++) {
		lf_entity_manager_update(entities(f), 1.0f / 60.0f);
		lf_town_watch_update(watch(f), 1.0 / 60.0);
		/* the guard never turns on the player or drops the rat */
		g_assert_true(lf_enemy_ai_get_target(lf_enemy_get_ai(LF_ENEMY(guard))) == rat);
		if (lf_enemy_ai_get_target(lf_enemy_get_ai(LF_ENEMY(rat))) == guard)
			rat_on_guard = TRUE;
		if (rat_on_guard && lf_entity_get_health(rat) < rat_health &&
		    lf_entity_get_health(guard) < guard_health)
			break;
	}
	g_assert_true(rat_on_guard);
	g_assert_cmpint(lf_entity_get_health(rat), <, rat_health);
	g_assert_cmpint(lf_entity_get_health(guard), <, guard_health);
	/* the guards' blows are no crime of the player's */
	g_assert_cmpint(lf_crime_system_get_crime(lf_session_get_crime(f->session)), ==, LF_CRIME_NONE);
}

static void
test_fallen(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GPtrArray) guards = NULL;
	g_autoptr(GError) error = NULL;
	LfWorldTime *clock;
	LfEntity *rat;
	guint first;
	guint i;

	(void)data;
	enable(f);
	go_to_town(f);
	rat = spawn_rat(f, 8.0f);
	answer(f);
	guards = defenders(f);
	first = guards->len;
	g_assert_cmpuint(first, >=, 2);

	/* --- the rat kills them all --- */
	for (i = 0; i < guards->len; i++)
		lf_entity_die(LF_ENTITY(g_ptr_array_index(guards, i)), rat);
	g_assert_cmpuint(lf_town_watch_get_defender_count(watch(f)), ==, 0);
	g_assert_cmpuint(lf_town_watch_get_fallen_count(watch(f)), ==, first);
	g_assert_cmpuint(lf_town_watch_get_available(watch(f)), ==, LF_TOWN_WATCH_ROSTER - first);

	/* --- the rest of the roster answers; then nobody is left --- */
	while (lf_town_watch_get_available(watch(f)) > 0) {
		g_autoptr(GPtrArray) more = NULL;

		g_assert_cmpuint(lf_town_watch_call(watch(f), rat, &error), >, 0);
		g_assert_no_error(error);
		more = defenders(f);
		for (i = 0; i < more->len; i++)
			lf_entity_die(LF_ENTITY(g_ptr_array_index(more, i)), rat);
	}
	g_assert_cmpuint(lf_town_watch_get_fallen_count(watch(f)), ==, LF_TOWN_WATCH_ROSTER);
	g_assert_cmpuint(lf_town_watch_call(watch(f), rat, &error), ==, 0);
	g_assert_no_error(error);

	/* --- an hour later the places are filled again --- */
	clock = lf_session_get_world_time(f->session);
	lf_world_time_from_seconds(clock, lf_world_time_to_seconds(clock) +
	                           (LF_TOWN_WATCH_RESPAWN_MINUTES - 1) * 60);
	g_assert_cmpuint(lf_town_watch_get_fallen_count(watch(f)), ==, LF_TOWN_WATCH_ROSTER);
	lf_world_time_from_seconds(clock, lf_world_time_to_seconds(clock) + 61);
	g_assert_cmpuint(lf_town_watch_get_fallen_count(watch(f)), ==, 0);
	g_assert_cmpuint(lf_town_watch_get_available(watch(f)), ==, LF_TOWN_WATCH_ROSTER);
	g_assert_cmpuint(lf_town_watch_call(watch(f), rat, &error), >=, 2);
	g_assert_no_error(error);
}

static void
test_help(
	Fixture       *f,
	gconstpointer  data
){
	LfFactionTable *factions;
	LfCrimeSystem *crime;
	LfEntity *rat;
	gint faction;
	gint before;
	guint i;

	(void)data;
	enable(f);
	go_to_town(f);
	factions = lf_session_get_factions(f->session);
	crime = lf_session_get_crime(f->session);
	faction = lf_faction_table_get_region_faction(factions, TOWN_REGION);
	before = faction >= 0 ? lf_faction_table_get_reputation(factions, faction) : 0;

	/* --- a rat the player never touched: no reward --- */
	rat = spawn_rat(f, 6.0f);
	answer(f);
	lf_entity_die(rat, NULL);
	g_assert_cmpuint(f->helped, ==, 0);
	g_assert_cmpuint(lf_town_watch_get_helped_count(watch(f)), ==, 0);

	/* --- the player hurts and kills one: the town is grateful, the
	 * watch arrests nobody --- */
	rat = spawn_rat(f, 6.0f);
	lf_entity_damage(rat, 1, LF_DAMAGE_SOURCE_MELEE, player(f));
	lf_entity_die(rat, player(f));
	lf_crime_system_update(crime, f->session, 0.1);
	answer(f);
	g_assert_cmpint(lf_crime_system_get_crime(crime), ==, LF_CRIME_NONE);
	g_assert_false(lf_crime_system_is_arrested(crime));
	g_assert_cmpuint(f->helped, ==, 1);
	g_assert_cmpuint(lf_town_watch_get_helped_count(watch(f)), ==, 1);
	if (faction >= 0) {
		g_assert_cmpint(f->helped_delta, ==, LF_TOWN_WATCH_REPUTATION);
		g_assert_cmpint(lf_faction_table_get_reputation(factions, faction), ==,
		                before + LF_TOWN_WATCH_REPUTATION);
	} else {
		g_test_message("the fixture's region has no faction: no reputation to check");
	}

	/* --- a defender killed it after the player's blow: still help --- */
	rat = spawn_rat(f, 6.0f);
	answer(f);
	lf_entity_damage(rat, 1, LF_DAMAGE_SOURCE_MELEE, player(f));
	{
		g_autoptr(GPtrArray) guards = NULL;

		guards = defenders(f);
		g_assert_cmpuint(guards->len, >, 0);
		lf_entity_die(rat, LF_ENTITY(g_ptr_array_index(guards, 0)));
	}
	g_assert_cmpuint(f->helped, ==, 2);

	/* --- the day's cap --- */
	for (i = 0; i < 2 * LF_TOWN_WATCH_REPUTATION_PER_DAY; i++) {
		rat = spawn_rat(f, 6.0f);
		lf_entity_damage(rat, 1, LF_DAMAGE_SOURCE_MELEE, player(f));
		lf_entity_die(rat, player(f));
	}
	g_assert_cmpuint(f->helped, ==, 2 + 2 * LF_TOWN_WATCH_REPUTATION_PER_DAY);
	if (faction >= 0) {
		g_assert_cmpint(f->helped_delta, ==, LF_TOWN_WATCH_REPUTATION_PER_DAY);
		g_assert_cmpint(lf_faction_table_get_reputation(factions, faction), ==,
		                before + LF_TOWN_WATCH_REPUTATION_PER_DAY);
	}
	g_assert_cmpint(lf_crime_system_get_crime(crime), ==, LF_CRIME_NONE);

	/* --- switched off: no reward --- */
	g_object_set(lf_session_get_config(f->session), "ai-town-watch", FALSE, NULL);
	rat = spawn_rat(f, 6.0f);
	lf_entity_damage(rat, 1, LF_DAMAGE_SOURCE_MELEE, player(f));
	lf_entity_die(rat, player(f));
	g_assert_cmpuint(f->helped, ==, 2 + 2 * LF_TOWN_WATCH_REPUTATION_PER_DAY);
}

static void
test_crime(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GPtrArray) guards = NULL;
	guint i;

	(void)data;
	enable(f);
	go_to_town(f);
	(void)spawn_rat(f, 8.0f);
	answer(f);
	guards = defenders(f);
	g_assert_cmpuint(guards->len, >=, 2);

	/* hurting a defender is assault, and the watch turns on the player */
	lf_entity_damage(LF_ENTITY(g_ptr_array_index(guards, 0)), 1, LF_DAMAGE_SOURCE_MELEE, player(f));
	g_assert_cmpint(lf_crime_system_get_crime(lf_session_get_crime(f->session)), ==,
	                LF_CRIME_ASSAULT);
	lf_town_watch_update(watch(f), 0.1);
	g_assert_cmpuint(lf_town_watch_get_defender_count(watch(f)), ==, 0);
	for (i = 0; i < guards->len; i++) {
		LfEnemy *guard;

		guard = LF_ENEMY(g_ptr_array_index(guards, i));
		g_assert_false(lf_enemy_is_defender(guard));
		g_assert_true(lf_enemy_is_hostile(guard));
		g_assert_true(lf_enemy_ai_get_target(lf_enemy_get_ai(guard)) == player(f));
	}
	/* no defending a wanted player */
	answer(f);
	g_assert_cmpuint(f->hooked, ==, 1);
}

static void
test_dismiss(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfWorld *world;
	LfArrivalPoint arrival;
	LfEntity *rat;
	guint count;

	(void)data;
	enable(f);
	go_to_town(f);
	rat = spawn_rat(f, 8.0f);
	answer(f);
	g_assert_cmpuint(lf_town_watch_get_defender_count(watch(f)), >=, 2);
	count = lf_entity_manager_get_count(entities(f));

	/* --- the rat dies: ten quiet seconds later they walk away --- */
	lf_entity_die(rat, NULL);
	lf_town_watch_update(watch(f), 5.0);
	g_assert_cmpuint(lf_town_watch_get_defender_count(watch(f)), >=, 2);
	lf_town_watch_update(watch(f), 5.0);
	g_assert_cmpuint(lf_town_watch_get_defender_count(watch(f)), ==, 0);
	g_assert_cmpuint(lf_entity_manager_get_count(entities(f)), <, count);
	/* walking away is no death */
	g_assert_cmpuint(lf_town_watch_get_fallen_count(watch(f)), ==, 0);

	/* --- a new incident counts its waves again --- */
	rat = spawn_rat(f, 8.0f);
	answer(f);
	g_assert_cmpuint(f->hooked, ==, 2);

	/* --- the option off: they leave at once --- */
	g_object_set(lf_session_get_config(f->session), "ai-town-watch", FALSE, NULL);
	lf_town_watch_update(watch(f), 0.1);
	g_assert_cmpuint(lf_town_watch_get_defender_count(watch(f)), ==, 0);
	enable(f);
	answer(f);
	g_assert_cmpuint(lf_town_watch_get_defender_count(watch(f)), >=, 2);

	/* --- the player leaves the town: they leave too, nothing more is
	 * called in the wilderness --- */
	world = lf_session_get_world(f->session);
	g_assert_true(lf_world_teleport_map_pixel(world, LF_TS_EMPTY_X, LF_TS_EMPTY_Y,
	                                          LF_ARRIVAL_ORIGIN, &error));
	g_assert_no_error(error);
	g_assert_true(lf_world_get_arrival(world, &arrival));
	lf_session_teleport_player(f->session, arrival.position);
	lf_world_update(world, arrival.position, 0.0, NULL);
	lf_town_watch_update(watch(f), 0.1);
	g_assert_cmpuint(lf_town_watch_get_defender_count(watch(f)), ==, 0);
	rat = spawn_rat(f, 8.0f);
	g_assert_false(lf_town_watch_is_threat(watch(f), rat));
	answer(f);
	g_assert_cmpuint(lf_town_watch_get_defender_count(watch(f)), ==, 0);
	g_assert_cmpuint(lf_town_watch_call(watch(f), rat, &error), ==, 0);
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
}

/* the session's sound requests: the last clip */
static void
on_sound(
	LfSession *session,
	gint       clip,
	gboolean   positional,
	gdouble    x,
	gdouble    y,
	gdouble    z,
	gdouble    volume,
	gpointer   user_data
){
	(void)session;
	(void)positional;
	(void)x;
	(void)y;
	(void)z;
	(void)volume;
	if (clip == lf_sound_clip_from_name(LF_TOWN_WATCH_CALL_SOUND))
		(*(guint *)user_data)++;
}

/* G9: the guards' "Halt!" with every call; a quest's foe is left to the
 * player (no call, no defender takes it on, a defender after one lets it
 * be) */
static void
test_sound_and_quest_foes(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GPtrArray) guards = NULL;
	g_autoptr(GError) error = NULL;
	LfEntity *quarry;
	LfEntity *rat;
	guint halts;
	guint i;

	(void)data;
	g_assert_cmpint(lf_sound_clip_from_name(LF_TOWN_WATCH_CALL_SOUND), !=, LF_SOUND_CLIP_NONE);
	halts = 0;
	g_signal_connect(f->session, "sound", G_CALLBACK(on_sound), &halts);
	enable(f);
	go_to_town(f);

	/* --- a quest's foe near the player: no threat, no call --- */
	quarry = spawn_rat(f, 6.0f);
	g_assert_true(lf_town_watch_is_threat(watch(f), quarry));
	lf_enemy_set_quest_foe(LF_ENEMY(quarry), TRUE);
	g_assert_true(lf_enemy_is_quest_foe(LF_ENEMY(quarry)));
	g_assert_false(lf_town_watch_is_threat(watch(f), quarry));
	answer(f);
	answer(f);
	g_assert_cmpuint(lf_town_watch_get_defender_count(watch(f)), ==, 0);
	g_assert_cmpuint(lf_town_watch_call(watch(f), quarry, &error), ==, 0);
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_cmpuint(halts, ==, 0);

	/* --- an ordinary rat: the guards come calling "Halt!" --- */
	rat = spawn_rat(f, 8.0f);
	answer(f);
	guards = defenders(f);
	g_assert_cmpuint(guards->len, >=, 2);
	g_assert_cmpuint(halts, ==, 1);
	for (i = 0; i < guards->len; i++) {
		LfEnemy *guard;

		guard = LF_ENEMY(g_ptr_array_index(guards, i));
		/* the enemy AI's watch rule: the rat yes, the quest's foe never */
		g_assert_true(lf_enemy_is_watch_foe(guard, LF_ENEMY(rat)));
		g_assert_false(lf_enemy_is_watch_foe(guard, LF_ENEMY(quarry)));
		g_assert_false(lf_enemy_is_watch_foe(LF_ENEMY(quarry), guard));
	}

	/* --- a defender set on the quest's foe lets it be at the next tick
	 * (and goes for the rat) --- */
	lf_enemy_ai_set_target(lf_enemy_get_ai(LF_ENEMY(g_ptr_array_index(guards, 0))), quarry);
	lf_town_watch_update(watch(f), 0.1);
	g_assert_true(lf_enemy_ai_get_target(lf_enemy_get_ai(LF_ENEMY(g_ptr_array_index(guards, 0)))) == rat);
}

/* G9: with ai.town-watch-indoors the watch comes into the town's shops,
 * taverns and houses, at the door; without it, indoors is the player's */
static void
test_indoors(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GPtrArray) guards = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(LfLocation) town = NULL;
	LfArrivalPoint arrival;
	LfWorld *world;
	LfEntity *rat;
	guint r;
	guint l;
	guint i;

	(void)data;
	enable(f);
	go_to_town(f);
	world = lf_session_get_world(f->session);
	g_assert_true(lf_maps_file_find_location(lf_world_get_maps(world), NULL, LF_TS_TOWN_NAME, &r, &l, &error));
	town = lf_maps_file_get_location(lf_world_get_maps(world), r, l, &error);
	g_assert_no_error(error);
	g_assert_true(lf_world_enter_building(world, town, 0, 0, 1, -1, &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_world_get_space(world), ==, LF_SPACE_INTERIOR);
	g_assert_true(lf_world_get_arrival(world, &arrival));
	lf_session_teleport_player(f->session, arrival.position);

	/* --- off indoors: the monster is the player's --- */
	g_object_set(lf_session_get_config(f->session), "ai-town-watch-indoors", FALSE, NULL);
	rat = spawn_rat(f, 3.0f);
	g_assert_false(lf_town_watch_is_threat(watch(f), rat));
	answer(f);
	g_assert_cmpuint(lf_town_watch_get_defender_count(watch(f)), ==, 0);

	/* --- on (the default): they come in at the door --- */
	g_object_set(lf_session_get_config(f->session), "ai-town-watch-indoors", TRUE, NULL);
	g_assert_true(lf_town_watch_is_threat(watch(f), rat));
	answer(f);
	guards = defenders(f);
	g_assert_cmpuint(guards->len, >=, 2);
	g_assert_cmpuint(guards->len, <=, 4);
	g_assert_cmpuint(f->called, ==, 1);
	for (i = 0; i < guards->len; i++) {
		gfloat feet[3];

		lf_entity_get_position(LF_ENTITY(g_ptr_array_index(guards, i)), feet);
		g_assert_cmpfloat(distance3(feet, arrival.position), <=, 2.0f);
		g_assert_true(lf_enemy_ai_get_target(lf_enemy_get_ai(LF_ENEMY(g_ptr_array_index(guards, i)))) == rat);
	}

	/* --- the rat dies: they leave after the quiet time, as outside --- */
	lf_entity_die(rat, NULL);
	lf_town_watch_update(watch(f), 5.0);
	lf_town_watch_update(watch(f), 5.5);
	g_assert_cmpuint(lf_town_watch_get_defender_count(watch(f)), ==, 0);
}

static void
test_save(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GPtrArray) guards = NULL;
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GVariant) plain = NULL;
	g_autoptr(GError) error = NULL;
	LfItemTemplateTable *templates;
	LfEntity *guard;
	LfEntity *rat;

	(void)data;
	enable(f);
	go_to_town(f);
	templates = lf_session_get_item_templates(f->session);
	rat = spawn_rat(f, 8.0f);
	answer(f);
	guards = defenders(f);
	g_assert_cmpuint(guards->len, >=, 1);
	guard = LF_ENTITY(g_ptr_array_index(guards, 0));

	/* the defender's record carries the flag; a plain enemy's has none */
	state = lf_entity_save_state(guard);
	g_assert_true(g_variant_lookup(state, "defender", "b", NULL));
	plain = lf_entity_save_state(rat);
	g_assert_false(g_variant_lookup(plain, "defender", "b", NULL));

	/* restored onto a plain guard, it defends again; the old layout
	 * (no key) reads as no defender */
	lf_enemy_set_defender(LF_ENEMY(guard), FALSE);
	g_assert_true(lf_entity_restore_state(guard, state, templates, &error));
	g_assert_no_error(error);
	g_assert_true(lf_enemy_is_defender(LF_ENEMY(guard)));
	{
		GVariantDict dict;
		g_autoptr(GVariant) old = NULL;

		g_variant_dict_init(&dict, state);
		g_variant_dict_remove(&dict, "defender");
		old = g_variant_ref_sink(g_variant_dict_end(&dict));
		g_assert_true(lf_entity_restore_state(guard, old, templates, &error));
		g_assert_no_error(error);
		g_assert_false(lf_enemy_is_defender(LF_ENEMY(guard)));
	}
}

static const gchar watch_script[] =
	"local ok = true\n"
	"local function check(cond, what)\n"
	"  if not cond then lf.log('watch: ' .. what) ; ok = false end\n"
	"end\n"
	"function on_tick(ev)\n"
	"  check(lf.watch.enabled() == false, 'off by default')\n"
	"  lf.config_set('ai.town-watch', true)\n"
	"  check(lf.watch.enabled() == true, 'enabled')\n"
	"  check(lf.watch.defenders() == 0, 'defenders')\n"
	"  check(lf.watch.fallen() == 0, 'fallen')\n"
	"  check(lf.watch.available() == 6, 'available')\n"
	"  check(lf.watch.helped() == 0, 'helped')\n"
	"  check(lf.watch.calls() == 0, 'calls')\n"
	"  check(pcall(lf.watch.call) == false, 'no threat outside a town')\n"
	"  check(pcall(lf.watch.is_threat, '999999') == false, 'unknown entity')\n"
	"  check(lf.watch.dismiss() == true, 'dismiss')\n"
	"  if ok then lf.test.quit(0) else lf.test.quit(3) end\n"
	"end\n"
	"lf.on('post-update', 'on_tick')\n";

static void
test_script(void)
{
	LfTsWorld world;
	g_autofree gchar *script = NULL;
	g_autofree gchar *out = NULL;
	gint status;
	const gchar *args[] = { "--no-window", "--new-game", "--quick-start", "--frames", "20",
	                        "--script", NULL, NULL };

	lf_ts_world_setup(&world);
	lf_tm_add_m3_data(world.arena2);
	lf_tm6_add_m6_data(world.arena2);
	script = g_build_filename(world.root, "watch.lua", NULL);
	g_assert_true(g_file_set_contents(script, watch_script, -1, NULL));
	args[6] = script;
	status = lf_ts_run_librefall(world.arena2, args, &out, NULL);
	if (status != 0)
		g_printerr("%s\n", out != NULL ? out : "");
	g_assert_cmpint(status, ==, 0);
	lf_ts_world_teardown(&world);
}

int
main(
	int    argc,
	char **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add("/town-watch/off", Fixture, NULL, fixture_setup, test_off, fixture_teardown);
	g_test_add("/town-watch/call", Fixture, NULL, fixture_setup, test_call, fixture_teardown);
	g_test_add("/town-watch/targets", Fixture, NULL, fixture_setup, test_targets, fixture_teardown);
	g_test_add("/town-watch/fallen", Fixture, NULL, fixture_setup, test_fallen, fixture_teardown);
	g_test_add("/town-watch/help", Fixture, NULL, fixture_setup, test_help, fixture_teardown);
	g_test_add("/town-watch/crime", Fixture, NULL, fixture_setup, test_crime, fixture_teardown);
	g_test_add("/town-watch/dismiss", Fixture, NULL, fixture_setup, test_dismiss, fixture_teardown);
	g_test_add("/town-watch/save", Fixture, NULL, fixture_setup, test_save, fixture_teardown);
	g_test_add("/town-watch/sound-and-quest-foes", Fixture, NULL, fixture_setup, test_sound_and_quest_foes,
	           fixture_teardown);
	g_test_add("/town-watch/indoors", Fixture, NULL, fixture_setup, test_indoors, fixture_teardown);
	g_test_add_func("/town-watch/script", test_script);
	return g_test_run();
}
