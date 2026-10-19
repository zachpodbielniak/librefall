/*
 * test-world-bosses.c - offline world bosses (M13, U13.4)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hermetic: the session cases use the synthetic world
 * (fixtures/lf-test-session.c, fixtures/lf-test-m3.c).  Covered: the
 * naming rule (stable, varied, our own words), the kinds by level, the
 * scaling (level, party), the phase thresholds; in a session the option
 * off, the first timer, stirring (name, kind, a wilderness site near a
 * town, the announcement), standing up (a champion with the boss's name,
 * health and blows scaled, the spawned hook), the phases (harder blows,
 * adds), the party tag, the kill (the defeated hook with its tag, the
 * timer, the next boss), the body's loot (the extra pieces, the
 * signature on the first kill), standing up at the site from the
 * street, the save round trip and the state's refusals; lf.bosses from
 * Lua.
 */

#include <librefall.h>
#include <libregnum.h>
#include <math.h>
#include <string.h>

#include "fixtures/lf-test-m3.h"
#include "fixtures/lf-test-session.h"

/* =========================================================================
 * Pure rules
 * ========================================================================= */

static void
test_names(void)
{
	g_autoptr(GHashTable) seen = NULL;
	guint cycle;

	seen = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	for (cycle = 0; cycle < 64; cycle++) {
		g_autofree gchar *name = NULL;
		g_autofree gchar *again = NULL;

		name = lf_world_bosses_make_name(31, 4, cycle);
		again = lf_world_bosses_make_name(31, 4, cycle);
		g_assert_cmpstr(name, ==, again);
		g_assert_nonnull(strchr(name, ' '));
		g_assert_true(g_ascii_isupper(name[0]));
		g_hash_table_add(seen, g_steal_pointer(&name));
	}
	/* varied: most cycles get their own name */
	g_assert_cmpuint(g_hash_table_size(seen), >, 48);

	/* the region and the seed change it too */
	{
		g_autofree gchar *a = lf_world_bosses_make_name(31, 4, 0);
		g_autofree gchar *b = lf_world_bosses_make_name(31, 5, 0);
		g_autofree gchar *c = lf_world_bosses_make_name(32, 4, 0);
		g_autofree gchar *d = lf_world_bosses_make_name(31, 6, 0);

		g_assert_true(g_strcmp0(a, b) != 0 || g_strcmp0(a, c) != 0 || g_strcmp0(a, d) != 0);
	}
}

static void
test_rules(void)
{
	gdouble health;
	gdouble damage;
	gint level;

	/* kinds by level: early, middle, later, top */
	for (level = 1; level <= 30; level++) {
		gint mobile;

		mobile = lf_world_bosses_pick_mobile(5, 2, (guint)level, level);
		g_assert_cmpint(mobile, ==, lf_world_bosses_pick_mobile(5, 2, (guint)level, level));
		if (level < 6)
			g_assert_true(mobile == 24 || mobile == 16 || mobile == 14);
		else if (level < 12)
			g_assert_true(mobile == 16 || mobile == 22 || mobile == 9 || mobile == 24);
		else if (level < 18)
			g_assert_true(mobile == 22 || mobile == 32 || mobile == 34 || mobile == 30);
		else
			g_assert_true(mobile == 33 || mobile == 31 || mobile == 30 || mobile == 34);
	}

	/* scaling */
	lf_world_bosses_scale(1, 1, &health, &damage);
	g_assert_cmpfloat(health, ==, 1.0);
	g_assert_cmpfloat(damage, ==, 1.0);
	lf_world_bosses_scale(21, 1, &health, &damage);
	g_assert_cmpfloat_with_epsilon(health, 2.0, 1e-9);
	g_assert_cmpfloat_with_epsilon(damage, 1.4, 1e-9);
	lf_world_bosses_scale(1, 5, &health, &damage);
	g_assert_cmpfloat_with_epsilon(health, 4.6, 1e-9);
	g_assert_cmpfloat_with_epsilon(damage, 1.4, 1e-9);

	/* phases */
	g_assert_cmpuint(lf_world_bosses_phase_for(100, 100), ==, 1);
	g_assert_cmpuint(lf_world_bosses_phase_for(67, 100), ==, 1);
	g_assert_cmpuint(lf_world_bosses_phase_for(66, 100), ==, 2);
	g_assert_cmpuint(lf_world_bosses_phase_for(34, 100), ==, 2);
	g_assert_cmpuint(lf_world_bosses_phase_for(33, 100), ==, 3);
	g_assert_cmpuint(lf_world_bosses_phase_for(0, 100), ==, 3);
	g_assert_cmpuint(lf_world_bosses_phase_for(5, 0), ==, 1);
	g_assert_cmpfloat(lf_world_bosses_phase_damage(1), ==, 1.0);
	g_assert_cmpfloat(lf_world_bosses_phase_damage(2), ==, 1.25);
	g_assert_cmpfloat(lf_world_bosses_phase_damage(3), ==, 1.5);
}

/* =========================================================================
 * Session fixture
 * ========================================================================= */

typedef struct {
	LfTsWorld      world;
	LfSession     *session;
	LfWorldBosses *bosses;
} Fx;

static void
fx_setup(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(LfNewGameOptions) options = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *saves = NULL;

	(void)data;
	lf_ts_world_setup(&f->world);
	lf_tm_add_m3_data(f->world.arena2);
	saves = g_build_filename(f->world.root, "saves", NULL);
	g_object_set(f->world.config, "debug-seed", 17, "saves-dir", saves, "debug-god-mode", TRUE, NULL);
	f->session = lf_ts_world_new_session(&f->world);
	options = lf_new_game_options_new_from_config(f->world.config);
	g_assert_true(lf_new_game_start(f->session, options, &error));
	g_assert_no_error(error);
	f->bosses = lf_world_bosses_get_for_session(f->session);
	g_assert_nonnull(f->bosses);
	g_assert_true(lf_world_bosses_attach(f->session) == f->bosses);
	g_assert_true(lf_world_bosses_get_session(f->bosses) == f->session);
}

static void
fx_teardown(
	Fx            *f,
	gconstpointer  data
){
	(void)data;
	g_clear_object(&f->session);
	lf_ts_world_teardown(&f->world);
}

static LfEntity *
player(Fx *f)
{
	return LF_ENTITY(lf_session_get_player(f->session));
}

static void
pass_hours(
	Fx      *f,
	gdouble  hours
){
	lf_world_time_raise_time(lf_session_get_world_time(f->session), hours * 3600.0);
	lf_world_bosses_update(f->bosses);
}

typedef struct {
	guint  spawned;
	guint  defeated;
	gchar *tagged_by;
	gchar *name;
	gint64 defeats;
	GObject *subject;
} Spy;

static gboolean
on_boss_hook(
	LfHookEvent *event,
	gpointer     user_data
){
	Spy *spy;

	spy = (Spy *)user_data;
	g_free(spy->name);
	spy->name = g_strdup(lf_hook_event_get_string(event, "name"));
	spy->subject = (GObject *)lf_hook_event_get_subject(event);
	g_assert_cmpint(lf_hook_event_get_int(event, "party-size", 0), ==, 1);
	if (lf_hook_event_get_point(event) == LF_HOOK_WORLD_BOSS_SPAWNED) {
		spy->spawned++;
	} else {
		spy->defeated++;
		g_free(spy->tagged_by);
		spy->tagged_by = g_strdup(lf_hook_event_get_string(event, "tagged-by"));
		spy->defeats = lf_hook_event_get_int(event, "defeats", -1);
	}
	return FALSE;
}

static guint
count_adds(
	Fx      *f,
	guint64  boss
){
	LfEntityManager *entities;
	guint count;
	guint i;

	entities = lf_session_get_entities(f->session);
	count = 0;
	for (i = 0; i < lf_entity_manager_get_count(entities); i++) {
		LfEntity *entity;

		entity = lf_entity_manager_get_entity(entities, i);
		if (LF_IS_ENEMY(entity) && lf_enemy_get_summoner(LF_ENEMY(entity)) == boss)
			count++;
	}
	return count;
}

/* =========================================================================
 * A boss's life
 * ========================================================================= */

static void
test_session_cycle(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(LfWorldBoss) boss = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *first_name = NULL;
	g_autofree gchar *expected = NULL;
	Spy spy;
	guint handlers[2];
	LfEnemy *enemy;
	LfEntity *entity;
	LfMobileEnemy const *definition;
	gint region;
	gint base;
	guint64 load_id;
	guint64 now;

	(void)data;
	memset(&spy, 0, sizeof(spy));
	handlers[0] = lf_hook_bus_connect_full(f->world.hooks, LF_HOOK_WORLD_BOSS_SPAWNED, "test", on_boss_hook, &spy,
	                                       NULL, 0);
	handlers[1] = lf_hook_bus_connect_full(f->world.hooks, LF_HOOK_WORLD_BOSS_DEFEATED, "test", on_boss_hook, &spy,
	                                       NULL, 0);
	region = lf_world_bosses_get_player_region(f->bosses);
	g_assert_cmpint(region, ==, 0);

	/* --- off: no record, nothing stirs --- */
	g_assert_false(lf_world_bosses_is_enabled(f->bosses));
	pass_hours(f, 500.0);
	g_assert_null(lf_world_bosses_get(f->bosses, region));

	/* --- on: the region's first timer, then it stirs --- */
	g_object_set(f->world.config, "world-bosses-enabled", TRUE, "loot-tiers", TRUE, NULL);
	lf_world_bosses_update(f->bosses);
	boss = lf_world_bosses_get(f->bosses, region);
	g_assert_nonnull(boss);
	now = lf_world_time_to_seconds(lf_session_get_world_time(f->session));
	if (boss->state == LF_WORLD_BOSS_STATE_WAITING) {
		g_assert_cmpuint(boss->next_spawn, <=, now + 30 * 3600);
		pass_hours(f, 31.0);
	}
	g_clear_pointer(&boss, lf_world_boss_unref);
	boss = lf_world_bosses_get(f->bosses, region);
	g_assert_cmpint(boss->state, ==, LF_WORLD_BOSS_STATE_STIRRING);
	expected = lf_world_bosses_make_name(lf_session_get_seed(f->session), region, 0);
	g_assert_cmpstr(boss->name, ==, expected);
	g_assert_cmpstr(boss->region_name, !=, "");
	g_assert_cmpint(boss->mobile_id, ==, lf_world_bosses_pick_mobile(lf_session_get_seed(f->session), region, 0, 1));
	g_assert_cmpuint(boss->cycle, ==, 0);
	g_assert_cmpstr(boss->signature, !=, "");
	/* a wilderness site a few pixels from a town of the region */
	g_assert_cmpint(boss->site_x, >=, 0);
	g_assert_false(lf_maps_file_find_location_at_map_pixel(lf_world_get_maps(lf_session_get_world(f->session)),
	                                                       boss->site_x, boss->site_y, NULL, NULL, NULL));
	g_assert_true(g_strcmp0(boss->near, LF_TS_TOWN_NAME) == 0 || g_strcmp0(boss->near, LF_TS_DUNGEON_NAME) == 0);
	g_test_message("%s stirs at (%d, %d) near %s", boss->name, boss->site_x, boss->site_y, boss->near);
	first_name = g_strdup(boss->name);
	/* stirring does not stand it up away from its site */
	lf_world_bosses_update(f->bosses);
	g_clear_pointer(&boss, lf_world_boss_unref);
	boss = lf_world_bosses_get(f->bosses, region);
	g_assert_cmpint(boss->state, ==, LF_WORLD_BOSS_STATE_STIRRING);
	g_assert_cmpuint(spy.spawned, ==, 0);

	/* --- standing: a champion with its name, health and blows scaled --- */
	enemy = lf_world_bosses_spawn_near_player(f->bosses, 6.0f, &error);
	g_assert_no_error(error);
	g_assert_nonnull(enemy);
	g_assert_null(lf_world_bosses_spawn_near_player(f->bosses, 6.0f, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_FAILED);
	g_clear_error(&error);
	entity = LF_ENTITY(enemy);
	load_id = lf_entity_get_load_id(entity);
	g_assert_cmpuint(spy.spawned, ==, 1);
	g_assert_true(spy.subject == G_OBJECT(enemy));
	g_assert_cmpstr(spy.name, ==, first_name);
	g_assert_cmpstr(lf_entity_get_name(entity), ==, first_name);
	g_assert_cmpint(lf_enemy_get_rank(enemy), ==, LF_FOE_RANK_CHAMPION);
	g_assert_true(lf_enemy_is_hostile(enemy));
	g_assert_cmpint(lf_world_bosses_find(f->bosses, load_id), ==, region);
	g_assert_cmpint(lf_world_bosses_find(f->bosses, load_id + 1), ==, -1);
	definition = lf_enemy_get_definition(enemy);
	g_assert_nonnull(definition);
	base = lf_entity_get_max_health(entity);
	g_test_message("boss health %d, blows x%.2f", base, lf_enemy_get_damage_scale(enemy));
	g_assert_cmpint(base, >=, 8);
	g_assert_cmpfloat(lf_enemy_get_damage_scale(enemy), ==, 1.5);
	g_clear_pointer(&boss, lf_world_boss_unref);
	boss = lf_world_bosses_get(f->bosses, region);
	g_assert_cmpint(boss->state, ==, LF_WORLD_BOSS_STATE_STANDING);
	g_assert_cmpuint(boss->load_id, ==, load_id);
	g_assert_null(boss->tagged_by);

	/* --- the player's first blow tags it solo --- */
	lf_entity_damage(entity, 1, LF_DAMAGE_SOURCE_MELEE, player(f));
	g_clear_pointer(&boss, lf_world_boss_unref);
	boss = lf_world_bosses_get(f->bosses, region);
	g_assert_cmpstr(boss->tagged_by, ==, LF_WORLD_BOSSES_SOLO);
	g_assert_false(lf_world_bosses_tag(f->bosses, region, "raiders"));
	g_assert_false(lf_world_bosses_tag(f->bosses, region + 7, "raiders"));

	/* --- phase two: harder blows and adds --- */
	lf_entity_set_health(entity, (gint)(lf_entity_get_max_health(entity) * 0.6));
	lf_world_bosses_update(f->bosses);
	g_clear_pointer(&boss, lf_world_boss_unref);
	boss = lf_world_bosses_get(f->bosses, region);
	g_assert_cmpuint(boss->phase, ==, 2);
	g_assert_cmpfloat_with_epsilon(lf_enemy_get_damage_scale(enemy), 1.5 * 1.25, 1e-9);
	g_assert_cmpuint(count_adds(f, load_id), ==, 2);
	/* the same phase calls no more */
	lf_world_bosses_update(f->bosses);
	g_assert_cmpuint(count_adds(f, load_id), ==, 2);

	/* --- phase three --- */
	lf_entity_set_health(entity, (gint)(lf_entity_get_max_health(entity) * 0.2));
	lf_world_bosses_update(f->bosses);
	g_clear_pointer(&boss, lf_world_boss_unref);
	boss = lf_world_bosses_get(f->bosses, region);
	g_assert_cmpuint(boss->phase, ==, 3);
	g_assert_cmpfloat_with_epsilon(lf_enemy_get_damage_scale(enemy), 1.5 * 1.5, 1e-9);
	g_assert_cmpuint(count_adds(f, load_id), ==, 4);

	/* --- the kill: credited to the tag, the body's loot, the timer --- */
	lf_entity_die(entity, player(f));
	g_assert_cmpuint(spy.defeated, ==, 1);
	g_assert_cmpstr(spy.tagged_by, ==, LF_WORLD_BOSSES_SOLO);
	g_assert_cmpint(spy.defeats, ==, 1);
	{
		LfContainer *corpse;
		LfItemCollection *items;
		gboolean signature;
		guint i;

		corpse = lf_enemy_get_corpse(enemy);
		g_assert_nonnull(corpse);
		items = lf_container_get_items(corpse);
		g_assert_cmpuint(lf_item_collection_get_count(items), >=, 3);
		signature = FALSE;
		for (i = 0; i < lf_item_collection_get_count(items); i++) {
			if (lf_item_get_tier(lf_item_collection_get_item(items, i)) == LF_ITEM_TIER_LEGENDARY)
				signature = TRUE;
		}
		g_assert_true(signature);
	}
	g_clear_pointer(&boss, lf_world_boss_unref);
	boss = lf_world_bosses_get(f->bosses, region);
	g_assert_cmpint(boss->state, ==, LF_WORLD_BOSS_STATE_WAITING);
	g_assert_cmpuint(boss->defeats, ==, 1);
	g_assert_cmpuint(boss->cycle, ==, 1);
	g_assert_cmpuint(boss->load_id, ==, 0);
	now = lf_world_time_to_seconds(lf_session_get_world_time(f->session));
	g_assert_cmpuint(boss->next_spawn, ==, now + 120 * 3600);
	g_assert_cmpint(lf_world_bosses_find(f->bosses, load_id), ==, -1);

	/* --- the timer runs; the next boss of the region stirs --- */
	pass_hours(f, 119.0);
	g_clear_pointer(&boss, lf_world_boss_unref);
	boss = lf_world_bosses_get(f->bosses, region);
	g_assert_cmpint(boss->state, ==, LF_WORLD_BOSS_STATE_WAITING);
	pass_hours(f, 1.5);
	g_clear_pointer(&boss, lf_world_boss_unref);
	boss = lf_world_bosses_get(f->bosses, region);
	g_assert_cmpint(boss->state, ==, LF_WORLD_BOSS_STATE_STIRRING);
	g_clear_pointer(&expected, g_free);
	expected = lf_world_bosses_make_name(lf_session_get_seed(f->session), region, 1);
	g_assert_cmpstr(boss->name, ==, expected);
	g_assert_null(boss->tagged_by);

	/* --- the list --- */
	{
		g_autoptr(GPtrArray) list = NULL;

		list = lf_world_bosses_list(f->bosses);
		g_assert_cmpuint(list->len, ==, 1);
		g_assert_cmpint(((LfWorldBoss *)g_ptr_array_index(list, 0))->region, ==, region);
	}

	/* --- a new game forgets them --- */
	lf_world_bosses_reset(f->bosses);
	g_assert_null(lf_world_bosses_get(f->bosses, region));

	lf_hook_bus_disconnect(f->world.hooks, handlers[0]);
	lf_hook_bus_disconnect(f->world.hooks, handlers[1]);
	g_free(spy.name);
	g_free(spy.tagged_by);
}

static void
test_session_party(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfEnemy *solo;
	LfEnemy *raid;
	gint solo_health;
	gint raid_health;

	(void)data;
	g_object_set(f->world.config, "world-bosses-enabled", TRUE, NULL);
	solo = lf_world_bosses_spawn_near_player(f->bosses, 6.0f, &error);
	g_assert_no_error(error);
	solo_health = lf_entity_get_max_health(LF_ENTITY(solo));
	lf_entity_die(LF_ENTITY(solo), player(f));

	/* the raid form: a party of four, a boss of the same kind next cycle? the
	 * kind may change; compare against the base health of each */
	g_object_set(f->world.config, "world-bosses-party-size", 4, NULL);
	{
		g_autoptr(LfWorldBoss) stirred = lf_world_bosses_stir(f->bosses, 0, &error);   /* (transfer full) */

		g_assert_nonnull(stirred);
	}
	raid = lf_world_bosses_spawn_near_player(f->bosses, 6.0f, &error);
	g_assert_no_error(error);
	raid_health = lf_entity_get_max_health(LF_ENTITY(raid));
	g_test_message("solo %d (mobile %d), party of four %d (mobile %d)", solo_health, lf_enemy_get_mobile_id(solo),
	               raid_health, lf_enemy_get_mobile_id(raid));
	if (lf_enemy_get_mobile_id(solo) == lf_enemy_get_mobile_id(raid))
		g_assert_cmpint(raid_health, >, solo_health * 3);
	g_assert_cmpfloat_with_epsilon(lf_enemy_get_damage_scale(raid), 1.5 * 1.3, 1e-9);
	/* a second party cannot take the tag once given */
	g_assert_true(lf_world_bosses_tag(f->bosses, 0, "the-red-hand"));
	g_assert_false(lf_world_bosses_tag(f->bosses, 0, LF_WORLD_BOSSES_SOLO));
	g_assert_false(lf_world_bosses_tag(f->bosses, 0, ""));
	g_assert_null(lf_world_bosses_stir(f->bosses, 0, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_FAILED);
	g_clear_error(&error);
	g_assert_null(lf_world_bosses_stir(f->bosses, -1, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
}

/* standing up at its site from the street */
static void
test_session_site(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(LfWorldBoss) boss = NULL;
	g_autoptr(GError) error = NULL;
	LfWorld *world;
	guint i;

	(void)data;
	g_object_set(f->world.config, "world-bosses-enabled", TRUE, NULL);
	boss = lf_world_bosses_stir(f->bosses, 0, &error);
	g_assert_no_error(error);
	g_assert_nonnull(boss);
	world = lf_session_get_world(f->session);
	g_assert_true(lf_world_teleport_map_pixel(world, boss->site_x, boss->site_y, LF_ARRIVAL_ORIGIN, &error));
	g_assert_no_error(error);
	for (i = 0; i < 4; i++)
		lf_world_bosses_update(f->bosses);
	g_clear_pointer(&boss, lf_world_boss_unref);
	boss = lf_world_bosses_get(f->bosses, 0);
	g_assert_nonnull(boss);
	g_assert_cmpint(boss->state, ==, LF_WORLD_BOSS_STATE_STANDING);
	g_assert_nonnull(lf_entity_manager_find(lf_session_get_entities(f->session), boss->load_id));
}

/*
 * the leash (M13 gaps): a boss dragged further than world-bosses.leash
 * metres from its site breaks off and resets there: full health, its
 * first phase, its adds gone, its tag forgotten; the player's death resets
 * it too; a leash of 0 turns it off
 */
static void
test_session_leash(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(LfWorldBoss) boss = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(LfHookEvent) died = NULL;
	LfOverworld *overworld;
	LfEntity *entity;
	LfEnemy *enemy;
	LfWorld *world;
	gfloat home[3];
	gfloat at[3];
	gfloat far[3];
	gint max_health;
	guint64 load_id;
	guint i;

	(void)data;
	g_object_set(f->world.config, "world-bosses-enabled", TRUE, "world-bosses-leash", 120.0, NULL);
	boss = lf_world_bosses_stir(f->bosses, 0, &error);
	g_assert_no_error(error);
	world = lf_session_get_world(f->session);
	g_assert_true(lf_world_teleport_map_pixel(world, boss->site_x, boss->site_y, LF_ARRIVAL_ORIGIN, &error));
	g_assert_no_error(error);
	overworld = lf_world_get_overworld(world);
	for (i = 0; i < 4; i++)
		lf_world_bosses_update(f->bosses);
	g_clear_pointer(&boss, lf_world_boss_unref);
	boss = lf_world_bosses_get(f->bosses, 0);
	g_assert_cmpint(boss->state, ==, LF_WORLD_BOSS_STATE_STANDING);
	load_id = boss->load_id;
	enemy = LF_ENEMY(lf_entity_manager_find(lf_session_get_entities(f->session), load_id));
	entity = LF_ENTITY(enemy);
	max_health = lf_entity_get_max_health(entity);
	g_assert_true(lf_overworld_get_map_pixel_start(overworld, boss->site_x, boss->site_y, home));

	/* --- a fight: tagged, hurt into its second phase, with adds --- */
	lf_entity_damage(entity, max_health / 2, LF_DAMAGE_SOURCE_MELEE, player(f));
	lf_world_bosses_update(f->bosses);
	g_clear_pointer(&boss, lf_world_boss_unref);
	boss = lf_world_bosses_get(f->bosses, 0);
	g_assert_cmpuint(boss->phase, >=, 2);
	g_assert_cmpstr(boss->tagged_by, ==, LF_WORLD_BOSSES_SOLO);
	g_assert_cmpuint(count_adds(f, load_id), >, 0);

	/* --- near its site the leash holds nothing --- */
	lf_entity_get_position(entity, at);
	at[0] = home[0] + 60.0f;
	at[2] = home[2];
	lf_entity_set_position(entity, at);
	lf_world_bosses_update(f->bosses);
	lf_entity_get_position(entity, at);
	g_assert_cmpfloat(at[0], ==, home[0] + 60.0f);
	g_assert_cmpint(lf_entity_get_health(entity), <, max_health);

	/* --- dragged past 120 m: back at the site, whole, the fight forgotten --- */
	far[0] = home[0] + 200.0f;
	far[1] = home[1];
	far[2] = home[2];
	lf_entity_set_position(entity, far);
	lf_world_bosses_update(f->bosses);
	lf_entity_get_position(entity, at);
	g_assert_cmpfloat(fabsf(at[0] - home[0]) + fabsf(at[2] - home[2]), <, 0.01f);
	g_assert_cmpint(lf_entity_get_health(entity), ==, max_health);
	g_assert_cmpfloat(lf_enemy_get_damage_scale(enemy), ==, 1.5);
	g_assert_cmpuint(count_adds(f, load_id), ==, 0);
	g_clear_pointer(&boss, lf_world_boss_unref);
	boss = lf_world_bosses_get(f->bosses, 0);
	g_assert_cmpint(boss->state, ==, LF_WORLD_BOSS_STATE_STANDING);
	g_assert_cmpuint(boss->phase, ==, 1);
	g_assert_null(boss->tagged_by);
	g_assert_cmpuint(boss->load_id, ==, load_id);

	/* --- a new fight, then the player's death resets it as well --- */
	lf_entity_damage(entity, max_health / 3, LF_DAMAGE_SOURCE_MELEE, player(f));
	g_assert_cmpint(lf_entity_get_health(entity), <, max_health);
	lf_entity_set_position(entity, far);
	died = lf_hook_event_new(LF_HOOK_PLAYER_DIED);
	lf_hook_bus_emit(f->world.hooks, died);
	lf_entity_get_position(entity, at);
	g_assert_cmpfloat(fabsf(at[0] - home[0]) + fabsf(at[2] - home[2]), <, 0.01f);
	g_assert_cmpint(lf_entity_get_health(entity), ==, max_health);

	/* --- a leash of 0 lets it roam; the direct call still resets --- */
	g_object_set(f->world.config, "world-bosses-leash", 0.0, NULL);
	lf_entity_set_position(entity, far);
	lf_world_bosses_update(f->bosses);
	lf_entity_get_position(entity, at);
	g_assert_cmpfloat(at[0], ==, far[0]);
	g_assert_true(lf_world_bosses_leash_boss(f->bosses, 0));
	g_assert_false(lf_world_bosses_leash_boss(f->bosses, 0 + 5));
}

static void
test_session_save(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(GVariant) state = NULL;
	g_autofree gchar *printed = NULL;
	g_autofree gchar *name = NULL;
	LfSaveGame *save;
	LfEnemy *enemy;
	LfEntity *found;
	guint64 load_id;

	(void)data;
	g_object_set(f->world.config, "world-bosses-enabled", TRUE, NULL);
	enemy = lf_world_bosses_spawn_near_player(f->bosses, 6.0f, &error);
	g_assert_no_error(error);
	load_id = lf_entity_get_load_id(LF_ENTITY(enemy));
	name = g_strdup(lf_entity_get_name(LF_ENTITY(enemy)));
	lf_entity_damage(LF_ENTITY(enemy), 1, LF_DAMAGE_SOURCE_MELEE, player(f));
	state = lf_world_bosses_save_state(f->bosses);
	printed = g_variant_print(state, FALSE);

	save = lf_session_get_save_game(f->session);
	g_assert_true(lf_save_game_save(save, "bosses", LF_SAVE_KIND_MANUAL, "Boss", &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_save_game_get_section_version(save, LF_WORLD_BOSSES_SAVE_SECTION), ==, 2);
	lf_entity_die(LF_ENTITY(enemy), player(f));
	g_assert_true(lf_save_game_load(save, "bosses", &error));
	g_assert_no_error(error);
	{
		g_autoptr(GVariant) back = NULL;
		g_autofree gchar *text = NULL;

		back = lf_world_bosses_save_state(f->bosses);
		text = g_variant_print(back, FALSE);
		g_assert_cmpstr(text, ==, printed);
	}
	found = lf_entity_manager_find(lf_session_get_entities(f->session), load_id);
	g_assert_nonnull(found);
	g_assert_false(lf_entity_is_dead(found));
	g_assert_cmpstr(lf_entity_get_name(found), ==, name);
	g_assert_cmpint(lf_world_bosses_find(f->bosses, load_id), ==, 0);

	/* refusals leave everything as it was */
	{
		static const gchar * const broken[] = {
			"<'bosses'>",
			"{'other': <1>}",
			"{'bosses': <[{'region': <-1>}]>}",
			"{'bosses': <[{'region': <0>, 'state': <'asleep'>}]>}",
			"{'bosses': <[{'region': <0>, 'state': <'waiting'>, 'region-name': <'R'>, 'name': <''>, "
			"'near': <''>, 'signature': <''>, 'tagged-by': <''>, 'cycle': <uint32 0>, 'next-spawn': <uint64 0>, "
			"'load-id': <uint64 0>, 'phase': <uint32 9>, 'defeats': <uint32 0>, 'mobile-id': <-1>, 'level': <1>, "
			"'site-x': <-1>, 'site-y': <-1>}]>}",
			NULL
		};
		guint i;

		for (i = 0; broken[i] != NULL; i++) {
			g_autoptr(GVariant) bad = NULL;
			g_autoptr(GVariant) after = NULL;
			g_autofree gchar *text = NULL;

			g_clear_error(&error);
			bad = g_variant_parse(NULL, broken[i], NULL, NULL, &error);
			g_assert_no_error(error);
			g_assert_false(lf_world_bosses_restore_state(f->bosses, bad, &error));
			g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
			after = lf_world_bosses_save_state(f->bosses);
			text = g_variant_print(after, FALSE);
			g_assert_cmpstr(text, ==, printed);
		}
	}
}

/* =========================================================================
 * The weekly lockout and the mount (M19, U19.3)
 * ========================================================================= */

/* the legendary a boss's body holds, if any */
static gboolean
body_has_signature(LfEnemy *enemy)
{
	LfContainer *corpse;
	LfItemCollection *items;
	guint i;

	corpse = lf_enemy_get_corpse(enemy);
	g_assert_nonnull(corpse);
	items = lf_container_get_items(corpse);
	for (i = 0; i < lf_item_collection_get_count(items); i++)
		if (lf_item_get_tier(lf_item_collection_get_item(items, i)) == LF_ITEM_TIER_LEGENDARY)
			return TRUE;
	return FALSE;
}

/* stirs the region's boss, stands it up beside the player and kills it */
static LfEnemy *
kill_boss(
	Fx   *f,
	gint  region
){
	g_autoptr(LfWorldBoss) boss = NULL;
	g_autoptr(GError) error = NULL;
	LfEnemy *enemy;

	boss = lf_world_bosses_get(f->bosses, region);
	if (boss == NULL || boss->state == LF_WORLD_BOSS_STATE_WAITING) {
		g_clear_pointer(&boss, lf_world_boss_unref);
		boss = lf_world_bosses_stir(f->bosses, region, &error);
		g_assert_no_error(error);
	}
	enemy = lf_world_bosses_spawn_near_player(f->bosses, 6.0f, &error);
	g_assert_no_error(error);
	g_assert_nonnull(enemy);
	lf_entity_die(LF_ENTITY(enemy), player(f));
	return enemy;
}

/*
 * With world-bosses.weekly-lockout the signature drops once per game week:
 * the second kill of the same week drops the body's pieces and nothing
 * more, and the week's end opens the loot again.  Off, nothing changes.
 */
static void
test_session_lockout(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GVariant) back = NULL;
	g_autofree gchar *printed = NULL;
	LfWorldTime *clock;
	LfEnemy *enemy;
	gint64 until;
	gint region;

	(void)data;
	clock = lf_session_get_world_time(f->session);
	region = lf_world_bosses_get_player_region(f->bosses);
	/* every kill that is paid drops the signature; mounts are not in this test */
	g_object_set(f->world.config, "world-bosses-enabled", TRUE, "loot-tiers", TRUE,
	             "world-bosses-signature-chance", 1000, "world-bosses-mount-chance", 0, NULL);

	/* off (the default): kill after kill, a signature each time and no lockout */
	g_assert_true(body_has_signature(kill_boss(f, region)));
	g_assert_true(body_has_signature(kill_boss(f, region)));
	g_assert_cmpint(lf_world_bosses_get_lockout_until(f->bosses, region), ==, 0);

	/* on: the first kill pays and locks; the second of the same week pays nothing */
	g_object_set(f->world.config, "world-bosses-weekly-lockout", TRUE, NULL);
	enemy = kill_boss(f, region);
	g_assert_true(body_has_signature(enemy));
	until = lf_world_bosses_get_lockout_until(f->bosses, region);
	g_assert_cmpint(until, >, (gint64)lf_world_time_to_seconds(clock));
	g_assert_cmpint(until, <=, (gint64)lf_world_time_to_seconds(clock) + 7 * 86400);
	g_assert_cmpint(lf_world_bosses_get_lockout_until(f->bosses, region + 1), ==, 0);
	enemy = kill_boss(f, region);
	g_assert_false(body_has_signature(enemy));
	/* the body's pieces still drop: a weapon and an armour piece */
	g_assert_cmpuint(lf_item_collection_get_count(lf_container_get_items(lf_enemy_get_corpse(enemy))), >=, 2);
	g_assert_cmpint(lf_world_bosses_get_lockout_until(f->bosses, region), ==, until);

	/* the lockout is saved and loads back, whole */
	state = lf_world_bosses_save_state(f->bosses);
	printed = g_variant_print(state, FALSE);
	g_assert_nonnull(strstr(printed, "'lockouts': <[('solo', 'boss:"));
	lf_world_bosses_reset(f->bosses);
	g_assert_cmpint(lf_world_bosses_get_lockout_until(f->bosses, region), ==, 0);
	g_assert_true(lf_world_bosses_restore_state(f->bosses, state, NULL));
	g_assert_cmpint(lf_world_bosses_get_lockout_until(f->bosses, region), ==, until);
	back = lf_world_bosses_save_state(f->bosses);
	g_assert_true(g_variant_equal(state, back));

	/* the week turns: the loot is open again */
	lf_world_time_from_seconds(clock, (guint64)until + 60);
	g_assert_cmpint(lf_world_bosses_get_lockout_until(f->bosses, region), ==, 0);
	g_assert_true(body_has_signature(kill_boss(f, region)));
	g_assert_cmpint(lf_world_bosses_get_lockout_until(f->bosses, region), >, until);
}

/* a lockout or mount list the section cannot read is refused whole */
static void
test_session_lockout_refusals(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GVariant) before = NULL;
	g_autoptr(GVariant) good = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *printed = NULL;
	static const gchar * const broken[] = {
		"{'bosses': <@aa{sv} []>, 'lockouts': <'no'>}",
		"{'bosses': <@aa{sv} []>, 'lockouts': <[('', 'boss:0', int64 3)]>}",
		"{'bosses': <@aa{sv} []>, 'lockouts': <[('solo', 'boss:0', int64 3), ('solo', 'boss:0', int64 4)]>}",
		"{'bosses': <@aa{sv} []>, 'mounts': <[int32 -1]>}",
		"{'bosses': <@aa{sv} []>, 'mounts': <['x']>}",
		NULL
	};
	guint i;

	(void)data;
	g_object_set(f->world.config, "world-bosses-enabled", TRUE, NULL);
	good = g_variant_parse(NULL, "{'bosses': <@aa{sv} []>, "
	                             "'lockouts': <[('solo', 'boss:2', int64 5)]>, "
	                             "'mounts': <[int32 2]>}", NULL, NULL, &error);
	g_assert_no_error(error);
	g_assert_true(lf_world_bosses_restore_state(f->bosses, good, NULL));
	before = lf_world_bosses_save_state(f->bosses);
	printed = g_variant_print(before, FALSE);
	g_assert_true(lf_world_bosses_has_mount(f->bosses, 2));
	for (i = 0; broken[i] != NULL; i++) {
		g_autoptr(GVariant) bad = NULL;
		g_autoptr(GVariant) after = NULL;
		g_autofree gchar *text = NULL;

		bad = g_variant_parse(NULL, broken[i], NULL, NULL, &error);
		g_assert_no_error(error);
		g_assert_false(lf_world_bosses_restore_state(f->bosses, bad, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
		g_clear_error(&error);
		after = lf_world_bosses_save_state(f->bosses);
		text = g_variant_print(after, FALSE);
		g_assert_cmpstr(text, ==, printed);
	}
	/* a state without the two lists (a section converted by hand) is a book with none */
	g_clear_pointer(&good, g_variant_unref);
	good = g_variant_parse(NULL, "{'bosses': <@aa{sv} []>}", NULL, NULL, &error);
	g_assert_no_error(error);
	g_assert_true(lf_world_bosses_restore_state(f->bosses, good, NULL));
	g_assert_false(lf_world_bosses_has_mount(f->bosses, 2));
}

/*
 * The rare mount: world-bosses.mount-chance per mille of the paying kills,
 * once per region, a horse named for the boss added to the stable when
 * steeds are on; with steeds off nothing is won and nothing marked.
 */
static void
test_session_mount(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GPtrArray) owned = NULL;
	g_autofree gchar *expected = NULL;
	g_autoptr(LfWorldBoss) boss = NULL;
	LfSteeds *steeds;
	LfSteed *horse;
	LfEnemy *enemy;
	const gchar *coat;
	gint coat_value;
	gint region;

	(void)data;
	region = lf_world_bosses_get_player_region(f->bosses);
	steeds = lf_steeds_get_for_session(f->session);
	g_assert_nonnull(steeds);
	g_object_set(f->world.config, "world-bosses-enabled", TRUE, "world-bosses-mount-chance", 1000, NULL);

	/* steeds off: no stable, the mount is not won */
	g_assert_false(lf_steeds_is_enabled(steeds));
	kill_boss(f, region);
	g_assert_false(lf_world_bosses_has_mount(f->bosses, region));

	/* steeds on: the horse comes, named for the boss, in a rare coat; once */
	g_object_set(f->world.config, "steeds-enabled", TRUE, NULL);
	boss = lf_world_bosses_stir(f->bosses, region, NULL);
	g_assert_nonnull(boss);
	enemy = lf_world_bosses_spawn_near_player(f->bosses, 6.0f, NULL);
	g_assert_nonnull(enemy);
	expected = lf_server_raids_make_mount(boss->name, region, &coat);
	lf_entity_die(LF_ENTITY(enemy), player(f));
	g_assert_true(lf_world_bosses_has_mount(f->bosses, region));
	g_assert_cmpuint(lf_steeds_get_count(steeds, LF_STEED_KIND_HORSE), ==, 1);
	owned = lf_steeds_list(steeds);
	horse = (LfSteed *)g_ptr_array_index(owned, 0);
	g_assert_cmpstr(horse->name, ==, expected);
	g_assert_true(lf_enum_from_nick(LF_TYPE_HORSE_COAT, coat, &coat_value));
	g_assert_cmpint(horse->coat, ==, coat_value);
	kill_boss(f, region);
	g_assert_cmpuint(lf_steeds_get_count(steeds, LF_STEED_KIND_HORSE), ==, 1);

	/* another region's boss has its own mount */
	g_assert_false(lf_world_bosses_has_mount(f->bosses, region + 1));
}

/* =========================================================================
 * lf.bosses from Lua
 * ========================================================================= */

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
		"assert(not lf.bosses.enabled())\n"
		"assert(lf.bosses.region() == 0)\n"
		"assert(lf.bosses.state() == nil)\n"
		"local name = lf.bosses.stir()\n"
		"assert(type(name) == 'string' and #name > 3)\n"
		"assert(lf.bosses.state() == 'stirring')\n"
		"assert(lf.bosses.name(0) == name)\n"
		"assert(lf.bosses.site_x() >= 0 and lf.bosses.site_y() >= 0)\n"
		"assert(lf.bosses.phase() == 1)\n"
		"assert(lf.bosses.defeats() == 0)\n"
		"assert(lf.bosses.load_id() == nil)\n"
		"local id = lf.bosses.spawn(5)\n"
		"assert(id ~= nil)\n"
		"assert(lf.bosses.state() == 'standing')\n"
		"assert(lf.bosses.load_id() == id)\n"
		"assert(lf.bosses.find(id) == 0)\n"
		"assert(lf.entity.name(id) == name)\n"
		"assert(lf.bosses.tagged_by() == nil)\n"
		"assert(lf.bosses.tag(0, 'solo'))\n"
		"assert(lf.bosses.tagged_by() == 'solo')\n"
		"assert(not lf.bosses.tag(0, 'others'))\n"
		"assert(lf.bosses.signature() ~= nil)\n"
		"assert(lf.bosses.mobile() >= 0)\n"
		"assert(lf.bosses.next_spawn() ~= nil)\n"
		"assert(not pcall(lf.bosses.spawn))\n"
		"assert(lf.bosses.state(42) == nil)\n"
		"assert(not pcall(lf.bosses.stir, -3))\n"
		"ok = true\n";

	(void)data;
	if (!lrg_scripting_manager_is_available(lrg_scripting_manager_get_default(), LRG_SCRIPT_LANGUAGE_LUA)) {
		g_test_skip("no Lua backend in the linked libregnum");
		return;
	}
	dir = g_build_filename(g_get_user_data_dir(), "scripts", NULL);
	g_assert_cmpint(g_mkdir_with_parents(dir, 0700), ==, 0);
	path = g_build_filename(dir, "bosses.lua", NULL);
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

gint
main(
	gint    argc,
	gchar **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/world-bosses/names", test_names);
	g_test_add_func("/world-bosses/rules", test_rules);

#define ADD(path, func) g_test_add(path, Fx, NULL, fx_setup, func, fx_teardown)
	ADD("/world-bosses/session/cycle", test_session_cycle);
	ADD("/world-bosses/session/party", test_session_party);
	ADD("/world-bosses/session/site", test_session_site);
	ADD("/world-bosses/session/leash", test_session_leash);
	ADD("/world-bosses/session/save", test_session_save);
	ADD("/world-bosses/session/lockout", test_session_lockout);
	ADD("/world-bosses/session/lockout-refusals", test_session_lockout_refusals);
	ADD("/world-bosses/session/mount", test_session_mount);
	ADD("/world-bosses/script", test_script);
#undef ADD

	return g_test_run();
}
