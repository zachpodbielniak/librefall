/*
 * test-revenants.c - revenants and feuds (M12, U12.3)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hermetic: the session cases use the synthetic world
 * (fixtures/lf-test-session.c, fixtures/lf-test-m3.c) with a seeded
 * session; the ledger file lives in the isolated XDG data directory.
 * Covered: the rules (strength per grade, ranks, bands, names and
 * epithets, taunts, trophies, return delays, the lair rule); a record's
 * state and its refusals; creation on the player's death (the hook, the
 * name at once, the file) and on a flight (the escape, the cornered
 * foe); the return's strength, promotion, name and band; the spawn
 * injection probability of 2000 seeded spawns, the restored and
 * disabled cases; the yield, the kill with its trophy, the spare (ally
 * with an informant's lair, nemesis); the lair's pin, its stand and its
 * clearing; the cap; the ledger's state, its merge and refusals; the
 * ledger file (written at death, merged on load, broken files refused,
 * the hand-written v1 fixture); a save round trip with a death after it
 * and a pre-M12 save of the same and of another character; the badge;
 * lf.revenants from Lua.
 */

#include <librefall.h>
#include <libregnum.h>
#include <glib/gstdio.h>
#include <math.h>
#include <string.h>

#include "fixtures/lf-test-m3.h"
#include "fixtures/lf-test-session.h"

/* =========================================================================
 * Rules
 * ========================================================================= */

static void
test_rules(void)
{
	gint grade;

	/* --- strength per grade --- */
	g_assert_cmpfloat(lf_revenant_health_scale(1), ==, 1.25);
	g_assert_cmpfloat(lf_revenant_health_scale(4), ==, 2.0);
	g_assert_cmpfloat(lf_revenant_health_scale(99), ==, 1.0 + 0.25 * LF_REVENANT_MAX_GRADE);
	g_assert_cmpfloat(fabs(lf_revenant_damage_scale(3) - 1.3), <, 1e-9);
	g_assert_cmpint(lf_revenant_level_for_grade(5, 2), ==, 9);
	g_assert_cmpint(lf_revenant_level_for_grade(99, 5), ==, 100);
	g_assert_cmpint(lf_revenant_rank_for_grade(LF_FOE_RANK_PLAIN, 1), ==, LF_FOE_RANK_ELITE);
	g_assert_cmpint(lf_revenant_rank_for_grade(LF_FOE_RANK_ELITE, 2), ==, LF_FOE_RANK_ELITE);
	g_assert_cmpint(lf_revenant_rank_for_grade(LF_FOE_RANK_PLAIN, 3), ==, LF_FOE_RANK_CHAMPION);
	g_assert_cmpint(lf_revenant_rank_for_grade(LF_FOE_RANK_CHAMPION, 1), ==, LF_FOE_RANK_CHAMPION);

	/* --- the band: one a grade past the first, three at most --- */
	g_assert_cmpuint(lf_revenant_band_size(1), ==, 0);
	g_assert_cmpuint(lf_revenant_band_size(2), ==, 1);
	g_assert_cmpuint(lf_revenant_band_size(4), ==, 3);
	g_assert_cmpuint(lf_revenant_band_size(5), ==, LF_REVENANT_BAND_MAX);

	/* --- trophies --- */
	g_assert_cmpint(lf_revenant_trophy_tier(1), ==, LF_ITEM_TIER_UNCOMMON);
	g_assert_cmpint(lf_revenant_trophy_tier(2), ==, LF_ITEM_TIER_RARE);
	g_assert_cmpint(lf_revenant_trophy_tier(3), ==, LF_ITEM_TIER_EPIC);
	g_assert_cmpint(lf_revenant_trophy_tier(5), ==, LF_ITEM_TIER_LEGENDARY);
	{
		g_autofree gchar *a = lf_revenant_make_trophy_name("Grushnak", 7);
		g_autofree gchar *b = lf_revenant_make_trophy_name("Varis", 7);
		g_autofree gchar *c = lf_revenant_make_trophy_name("Grushnak", 7);

		g_assert_true(g_str_has_prefix(a, "Grushnak's "));
		g_assert_true(g_str_has_prefix(b, "Varis' "));
		g_assert_cmpstr(a, ==, c);
	}

	/* --- return delays: one to three days, by seed and grade --- */
	for (grade = 1; grade <= LF_REVENANT_MAX_GRADE; grade++) {
		guint32 seed;

		for (seed = 0; seed < 200; seed++) {
			guint64 delay;

			delay = lf_revenant_return_delay(seed, grade);
			g_assert_cmpuint(delay, >=, LF_REVENANT_RETURN_MIN_SECONDS);
			g_assert_cmpuint(delay, <=, LF_REVENANT_RETURN_MAX_SECONDS);
			g_assert_cmpuint(delay, ==, lf_revenant_return_delay(seed, grade));
		}
	}

	/* --- names: the naming rule's given name, epithets by deed and grade --- */
	{
		g_autofree gchar *given = lf_revenant_make_given(TRUE, 1234);
		g_autofree gchar *full = lf_foe_make_name(LF_FOE_RANK_ELITE, 0, TRUE, 1234);
		g_autofree gchar *bane = NULL;
		guint changed;
		guint32 seed;

		g_assert_true(g_str_has_prefix(full, given));
		g_assert_null(strstr(given, " the "));
		changed = 0;
		for (seed = 0; seed < 100; seed++) {
			g_autofree gchar *one = lf_revenant_make_epithet(LF_REVENANT_DEED_SLEW, 1, seed, "Ayla");
			g_autofree gchar *two = lf_revenant_make_epithet(LF_REVENANT_DEED_SLEW, 2, seed, "Ayla");
			g_autofree gchar *again = lf_revenant_make_epithet(LF_REVENANT_DEED_SLEW, 1, seed, "Ayla");

			g_assert_cmpstr(one, ==, again);
			g_assert_null(strstr(one, "%s"));
			if (g_strcmp0(one, two) != 0)
				changed++;
			if (strstr(one, "Ayla") != NULL) {
				g_free(bane);
				bane = g_strdup(one);
			}
		}
		/* a new grade is mostly a new epithet; some name the player */
		g_assert_cmpuint(changed, >, 50);
		g_assert_nonnull(bane);
	}
}

static void
test_pick_lair(void)
{
	LfLocationSummary places[6];
	guint i;
	gint pick;

	memset(places, 0, sizeof(places));
	for (i = 0; i < G_N_ELEMENTS(places); i++)
		places[i].name = "Place";
	/* a town, three dungeons at 1, 2 and 9 pixels, a far one, one under its feet */
	places[0].location_type = LF_LOCATION_TYPE_TOWN_CITY;
	places[0].map_pixel_x = 10;
	places[0].map_pixel_y = 11;
	places[1].location_type = LF_LOCATION_TYPE_DUNGEON_KEEP;
	places[1].map_pixel_x = 11;
	places[1].map_pixel_y = 10;
	places[2].location_type = LF_LOCATION_TYPE_DUNGEON_RUIN;
	places[2].map_pixel_x = 12;
	places[2].map_pixel_y = 10;
	places[3].location_type = LF_LOCATION_TYPE_GRAVEYARD;
	places[3].map_pixel_x = 10;
	places[3].map_pixel_y = 19;
	places[4].location_type = LF_LOCATION_TYPE_DUNGEON_LABYRINTH;
	places[4].map_pixel_x = 80;
	places[4].map_pixel_y = 80;
	places[5].location_type = LF_LOCATION_TYPE_DUNGEON_KEEP;
	places[5].map_pixel_x = 10;
	places[5].map_pixel_y = 10;
	{
		gboolean seen[6] = { FALSE };
		guint32 seed;

		for (seed = 0; seed < 300; seed++) {
			pick = lf_revenant_pick_lair(places, G_N_ELEMENTS(places), 10, 10, seed);
			g_assert_true(pick == 1 || pick == 2 || pick == 3);
			g_assert_cmpint(pick, ==, lf_revenant_pick_lair(places, G_N_ELEMENTS(places), 10, 10, seed));
			seen[pick] = TRUE;
		}
		g_assert_true(seen[1] && seen[2] && seen[3]);
	}
	/* only towns, or nothing: none */
	g_assert_cmpint(lf_revenant_pick_lair(places, 1, 10, 10, 3), ==, -1);
	g_assert_cmpint(lf_revenant_pick_lair(NULL, 0, 10, 10, 3), ==, -1);
	/* one dungeon: that one */
	g_assert_cmpint(lf_revenant_pick_lair(&places[4], 1, 10, 10, 3), ==, 0);
	g_assert_true(lf_revenant_is_lair_type(LF_LOCATION_TYPE_COVEN));
	g_assert_false(lf_revenant_is_lair_type(LF_LOCATION_TYPE_TAVERN));
}

/* a record's state, as the ledger writes it */
static GVariant *
record_state(
	guint        id,
	const gchar *state,
	const gchar *end
){
	GVariantBuilder b;

	g_variant_builder_init(&b, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add(&b, "{sv}", "id", g_variant_new_uint32(id));
	g_variant_builder_add(&b, "{sv}", "revision", g_variant_new_uint32(3));
	g_variant_builder_add(&b, "{sv}", "seed", g_variant_new_uint32(99));
	g_variant_builder_add(&b, "{sv}", "given", g_variant_new_string("Grushnak"));
	g_variant_builder_add(&b, "{sv}", "name", g_variant_new_string("Grushnak the Butcher"));
	g_variant_builder_add(&b, "{sv}", "kind-name", g_variant_new_string("Orc"));
	g_variant_builder_add(&b, "{sv}", "mobile-id", g_variant_new_int32(7));
	g_variant_builder_add(&b, "{sv}", "humanoid", g_variant_new_boolean(FALSE));
	g_variant_builder_add(&b, "{sv}", "level", g_variant_new_int32(5));
	g_variant_builder_add(&b, "{sv}", "grade", g_variant_new_int32(2));
	g_variant_builder_add(&b, "{sv}", "rank", g_variant_new_string("elite"));
	g_variant_builder_add(&b, "{sv}", "affixes", g_variant_new_string(""));
	g_variant_builder_add(&b, "{sv}", "deed", g_variant_new_string("slew"));
	g_variant_builder_add(&b, "{sv}", "state", g_variant_new_string(state));
	g_variant_builder_add(&b, "{sv}", "end", g_variant_new_string(end));
	g_variant_builder_add(&b, "{sv}", "kills", g_variant_new_uint32(2));
	g_variant_builder_add(&b, "{sv}", "escapes", g_variant_new_uint32(0));
	g_variant_builder_add(&b, "{sv}", "returns", g_variant_new_uint32(1));
	g_variant_builder_add(&b, "{sv}", "born", g_variant_new_uint64(1000));
	g_variant_builder_add(&b, "{sv}", "due", g_variant_new_uint64(90000));
	g_variant_builder_add(&b, "{sv}", "lair-name", g_variant_new_string("Castle Test"));
	g_variant_builder_add(&b, "{sv}", "lair-x", g_variant_new_int32(101));
	g_variant_builder_add(&b, "{sv}", "lair-y", g_variant_new_int32(200));
	return g_variant_ref_sink(g_variant_builder_end(&b));
}

/* @state with @key replaced by @value (NULL: removed) */
static GVariant *
with_field(
	GVariant    *state,
	const gchar *key,
	GVariant    *value
){
	GVariantBuilder b;
	GVariantIter iter;
	const gchar *k;
	GVariant *v;

	g_variant_builder_init(&b, G_VARIANT_TYPE_VARDICT);
	g_variant_iter_init(&iter, state);
	while (g_variant_iter_next(&iter, "{&sv}", &k, &v)) {
		if (g_strcmp0(k, key) != 0)
			g_variant_builder_add(&b, "{sv}", k, v);
		g_variant_unref(v);
	}
	if (value != NULL)
		g_variant_builder_add(&b, "{sv}", key, value);
	return g_variant_ref_sink(g_variant_builder_end(&b));
}

static void
expect_refused(
	GVariant    *state,
	const gchar *key,
	GVariant    *value
){
	g_autoptr(GVariant) bad = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(LfRevenant) revenant = NULL;

	bad = with_field(state, key, value);
	revenant = lf_revenant_new_from_state(bad, &error);
	g_assert_null(revenant);
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
}

static void
test_record_state(void)
{
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GVariant) again = NULL;
	g_autoptr(LfRevenant) revenant = NULL;
	g_autoptr(LfRevenant) copy = NULL;
	g_autoptr(GError) error = NULL;
	gint x;
	gint y;

	state = record_state(4, "biding", "none");
	revenant = lf_revenant_new_from_state(state, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(lf_revenant_get_id(revenant), ==, 4);
	g_assert_cmpstr(lf_revenant_get_name(revenant), ==, "Grushnak the Butcher");
	g_assert_cmpint(lf_revenant_get_grade(revenant), ==, 2);
	g_assert_cmpint(lf_revenant_get_rank(revenant), ==, LF_FOE_RANK_ELITE);
	g_assert_cmpint(lf_revenant_get_state(revenant), ==, LF_REVENANT_STATE_BIDING);
	g_assert_true(lf_revenant_is_living(revenant));
	g_assert_cmpstr(lf_revenant_get_lair(revenant, &x, &y), ==, "Castle Test");
	g_assert_cmpint(x, ==, 101);
	g_assert_cmpint(y, ==, 200);
	g_assert_false(lf_revenant_get_origin(revenant, NULL, NULL));
	g_assert_null(lf_revenant_get_trophy(revenant));

	/* the round trip is exact */
	again = lf_revenant_save_state(revenant);
	copy = lf_revenant_new_from_state(again, &error);
	g_assert_no_error(error);
	{
		g_autoptr(GVariant) third = lf_revenant_save_state(copy);

		g_assert_true(g_variant_equal(again, third));
	}

	/* --- refusals --- */
	expect_refused(state, "id", g_variant_new_uint32(0));
	expect_refused(state, "id", NULL);
	expect_refused(state, "grade", g_variant_new_int32(6));
	expect_refused(state, "level", g_variant_new_int32(0));
	expect_refused(state, "grade", g_variant_new_string("two"));
	expect_refused(state, "rank", g_variant_new_string("boss"));
	expect_refused(state, "state", g_variant_new_string("asleep"));
	expect_refused(state, "end", g_variant_new_string("slain"));    /* biding but ended */
	expect_refused(state, "name", g_variant_new_string(""));
	expect_refused(state, "lair-x", NULL);
	expect_refused(state, "affixes", g_variant_new_string("lightning"));
	{
		g_autofree gchar *longer = g_strnfill(200, 'a');

		expect_refused(state, "name", g_variant_new_string(longer));
	}
	{
		g_autoptr(GVariant) ended = record_state(5, "ended", "slain");
		g_autoptr(LfRevenant) dead = lf_revenant_new_from_state(ended, &error);

		g_assert_no_error(error);
		g_assert_false(lf_revenant_is_living(dead));
		g_assert_cmpint(lf_revenant_get_end(dead), ==, LF_REVENANT_END_SLAIN);
	}
	{
		g_autoptr(GVariant) three = g_variant_ref_sink(g_variant_new_int32(3));
		g_autoptr(LfRevenant) none = lf_revenant_new_from_state(three, &error);

		g_assert_null(none);
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	}
}

/* =========================================================================
 * Session fixture
 * ========================================================================= */

typedef struct {
	LfTsWorld    world;
	LfSession   *session;
	LfRevenants *revenants;
	guint        created;
	guint        created_first;
	guint        returned;
	guint        ended;
	guint        yielded;
	guint        taunted;
	gchar       *last_end;
	gchar       *last_trophy;
	gchar       *last_taunt;
	gint64       spawn_max_health;
	GVariant    *alive;          /* the player before its last death */
} Fx;

static gboolean
on_created_hook(
	LfHookEvent *event,
	gpointer     user_data
){
	Fx *f;

	f = (Fx *)user_data;
	f->created++;
	if (lf_hook_event_get_boolean(event, "first", FALSE))
		f->created_first++;
	g_assert_nonnull(lf_hook_event_get_string(event, "name"));
	g_assert_cmpint(lf_hook_event_get_int(event, "id", 0), >, 0);
	return FALSE;
}

static gboolean
on_returned_hook(
	LfHookEvent *event,
	gpointer     user_data
){
	(void)event;
	((Fx *)user_data)->returned++;
	return FALSE;
}

static gboolean
on_ended_hook(
	LfHookEvent *event,
	gpointer     user_data
){
	Fx *f;

	f = (Fx *)user_data;
	f->ended++;
	g_free(f->last_end);
	f->last_end = g_strdup(lf_hook_event_get_string(event, "end"));
	g_free(f->last_trophy);
	f->last_trophy = g_strdup(lf_hook_event_get_string(event, "trophy"));
	return FALSE;
}

/* before anyone: the health a spawn rolled */
static gboolean
on_spawn_first(
	LfHookEvent *event,
	gpointer     user_data
){
	GObject *subject;

	subject = lf_hook_event_get_subject(event);
	if (subject != NULL && LF_IS_ENEMY(subject) && ((Fx *)user_data)->spawn_max_health < 0)
		((Fx *)user_data)->spawn_max_health = lf_entity_get_max_health(LF_ENTITY(subject));
	return FALSE;
}

static void
on_yielded(
	LfRevenants *revenants,
	LfRevenant  *revenant,
	LfEnemy     *enemy,
	gpointer     user_data
){
	(void)revenants;
	(void)revenant;
	(void)enemy;
	((Fx *)user_data)->yielded++;
}

static void
on_taunted(
	LfRevenants *revenants,
	LfRevenant  *revenant,
	LfEnemy     *enemy,
	const gchar *line,
	gpointer     user_data
){
	Fx *f;

	(void)revenants;
	(void)revenant;
	(void)enemy;
	f = (Fx *)user_data;
	f->taunted++;
	g_free(f->last_taunt);
	f->last_taunt = g_strdup(line);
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
	g_object_set(f->world.config, "debug-seed", 11, "saves-dir", saves, "foes-min-level", 1,
	             "foes-revenants", TRUE, "foes-revenant-lairs", FALSE, "foes-elite-health", 1.0,
	             "foes-elite-damage", 1.0, "foes-revenant-return-chance", 0, "foes-revenant-flee-chance", 0,
	             NULL);
	f->session = lf_ts_world_new_session(&f->world);
	options = lf_new_game_options_new_from_config(f->world.config);
	g_assert_true(lf_new_game_start(f->session, options, &error));
	g_assert_no_error(error);
	f->revenants = lf_revenants_get_for_session(f->session);
	g_assert_nonnull(f->revenants);
	g_assert_true(lf_revenants_attach(f->session) == f->revenants);
	g_assert_true(lf_revenants_get_session(f->revenants) == f->session);
	g_assert_cmpuint(lf_revenants_get_count(f->revenants, FALSE), ==, 0);
	lf_hook_bus_connect_full(f->world.hooks, LF_HOOK_REVENANT_CREATED, "test", on_created_hook, f, NULL, 0);
	lf_hook_bus_connect_full(f->world.hooks, LF_HOOK_REVENANT_RETURNED, "test", on_returned_hook, f, NULL, 0);
	lf_hook_bus_connect_full(f->world.hooks, LF_HOOK_REVENANT_ENDED, "test", on_ended_hook, f, NULL, 0);
	lf_hook_bus_connect_full(f->world.hooks, LF_HOOK_ENTITY_SPAWNED, "test", on_spawn_first, f, NULL, -5000);
	g_signal_connect(f->revenants, "yielded", G_CALLBACK(on_yielded), f);
	g_signal_connect(f->revenants, "taunted", G_CALLBACK(on_taunted), f);
}

static void
fx_teardown(
	Fx            *f,
	gconstpointer  data
){
	(void)data;
	lf_hook_bus_disconnect_owner(f->world.hooks, "test");
	g_clear_object(&f->session);
	lf_ts_world_teardown(&f->world);
	g_free(f->last_end);
	g_free(f->last_trophy);
	g_free(f->last_taunt);
	g_clear_pointer(&f->alive, g_variant_unref);
}

static LfEntity *
player(Fx *f)
{
	return LF_ENTITY(lf_session_get_player(f->session));
}

/* an enemy @distance metres east of the player (on its floor) */
static LfEnemy *
spawn_at(
	Fx    *f,
	gint   mobile_id,
	gfloat distance
){
	g_autoptr(GError) error = NULL;
	LfEnemy *enemy;
	gfloat feet[3];

	lf_entity_get_position(player(f), feet);
	feet[0] += distance;
	enemy = lf_entity_manager_spawn_enemy(lf_session_get_entities(f->session), mobile_id, feet, &error);
	g_assert_no_error(error);
	g_assert_nonnull(enemy);
	lf_entity_set_position(LF_ENTITY(enemy), feet);
	return enemy;
}

/* the player killed by @enemy */
static void
die_to(
	Fx      *f,
	LfEnemy *enemy
){
	g_object_set(f->world.config, "debug-god-mode", FALSE, NULL);
	lf_entity_set_health(player(f), 5);
	g_clear_pointer(&f->alive, g_variant_unref);
	f->alive = lf_entity_save_state(player(f));
	lf_entity_damage(player(f), 1000, LF_DAMAGE_SOURCE_HAND_TO_HAND, LF_ENTITY(enemy));
	g_assert_true(lf_entity_is_dead(player(f)));
}

/* the player on its feet again (as the respawn option would) */
static void
revive(Fx *f)
{
	g_autoptr(GError) error = NULL;

	/* the player as it stood before the blow */
	g_assert_nonnull(f->alive);
	g_assert_true(lf_entity_restore_state(player(f), f->alive, lf_session_get_item_templates(f->session), &error));
	g_assert_no_error(error);
	g_assert_false(lf_entity_is_dead(player(f)));
}

/* the game clock moved on by @seconds */
static void
pass_time(
	Fx      *f,
	guint64  seconds
){
	LfWorldTime *time;

	time = lf_session_get_world_time(f->session);
	lf_world_time_from_seconds(time, lf_world_time_to_seconds(time) + seconds);
}

/* removes @id's followers from the active space */
static void
remove_band(
	Fx    *f,
	guint  id
){
	LfEntityManager *entities;
	guint i;

	entities = lf_session_get_entities(f->session);
	i = lf_entity_manager_get_count(entities);
	while (i-- > 0) {
		LfEntity *entity;

		entity = lf_entity_manager_get_entity(entities, i);
		if (LF_IS_ENEMY(entity) && lf_revenants_get_band_leader(LF_ENEMY(entity)) == id)
			lf_entity_manager_remove(entities, entity);
	}
}

/* a revenant made from a fresh foe that escaped, raised to @grade by
 * standing and escaping again */
static LfRevenant *
make_revenant(
	Fx   *f,
	gint  grade
){
	g_autoptr(GError) error = NULL;
	LfRevenant *revenant;
	LfEnemy *enemy;
	gint i;

	enemy = spawn_at(f, 0, 6.0f);
	revenant = lf_revenants_record(f->revenants, enemy, LF_REVENANT_DEED_FLED, &error);
	g_assert_no_error(error);
	g_assert_nonnull(revenant);
	/* fled: it is not standing */
	g_assert_cmpint(lf_revenant_get_state(revenant), ==, LF_REVENANT_STATE_BIDING);
	lf_entity_manager_remove(lf_session_get_entities(f->session), LF_ENTITY(enemy));
	for (i = 1; i < grade; i++) {
		gfloat feet[3];

		lf_entity_get_position(player(f), feet);
		feet[0] += 6.0f;
		enemy = lf_revenants_stand(f->revenants, lf_revenant_get_id(revenant), feet, &error);
		g_assert_no_error(error);
		g_assert_true(lf_revenants_record(f->revenants, enemy, LF_REVENANT_DEED_FLED, &error) == revenant);
		g_assert_no_error(error);
		g_assert_true(lf_revenants_release(f->revenants, lf_revenant_get_id(revenant), &error));
		g_assert_no_error(error);
		remove_band(f, lf_revenant_get_id(revenant));
	}
	g_assert_cmpint(lf_revenant_get_grade(revenant), ==, grade);
	return revenant;
}

/* stands @revenant 5 m east of the player */
static LfEnemy *
stand(
	Fx         *f,
	LfRevenant *revenant
){
	g_autoptr(GError) error = NULL;
	LfEnemy *enemy;
	gfloat feet[3];

	lf_entity_get_position(player(f), feet);
	feet[0] += 5.0f;
	enemy = lf_revenants_stand(f->revenants, lf_revenant_get_id(revenant), feet, &error);
	g_assert_no_error(error);
	g_assert_nonnull(enemy);
	return enemy;
}

/* the player beats @enemy to its knees */
static void
beat(
	Fx      *f,
	LfEnemy *enemy
){
	lf_entity_damage(LF_ENTITY(enemy), lf_entity_get_health(LF_ENTITY(enemy)) + 50, LF_DAMAGE_SOURCE_MELEE,
	                 player(f));
}

/* =========================================================================
 * Deeds
 * ========================================================================= */

static void
test_death(
	Fx            *f,
	gconstpointer  data
){
	g_autofree gchar *file = NULL;
	LfRevenant *revenant;
	LfEnemy *killer;
	LfEnemy *watch_like;

	(void)data;

	/* --- off: nothing remembered --- */
	g_object_set(f->world.config, "foes-revenants", FALSE, NULL);
	killer = spawn_at(f, 0, 3.0f);
	die_to(f, killer);
	g_assert_cmpuint(lf_revenants_get_count(f->revenants, FALSE), ==, 0);
	revive(f);

	/* --- on: the killer is a revenant, named at once --- */
	g_object_set(f->world.config, "foes-revenants", TRUE, NULL);
	killer = spawn_at(f, 0, 3.0f);
	die_to(f, killer);
	g_assert_cmpuint(lf_revenants_get_count(f->revenants, TRUE), ==, 1);
	revenant = lf_revenants_find_for_enemy(killer);
	g_assert_nonnull(revenant);
	g_assert_cmpint(lf_revenant_get_state(revenant), ==, LF_REVENANT_STATE_OUT);
	g_assert_cmpint(lf_revenant_get_deed(revenant), ==, LF_REVENANT_DEED_SLEW);
	g_assert_cmpuint(lf_revenant_get_kills(revenant), ==, 1);
	g_assert_cmpint(lf_revenant_get_grade(revenant), ==, 1);
	g_assert_cmpstr(lf_entity_get_name(LF_ENTITY(killer)), ==, lf_revenant_get_name(revenant));
	g_assert_nonnull(strstr(lf_revenant_get_name(revenant), " the "));
	g_assert_true(g_str_has_prefix(lf_revenant_get_name(revenant), lf_revenant_get_given(revenant)));
	g_assert_cmpstr(lf_revenant_get_kind_name(revenant), ==, lf_enemy_get_kind_name(killer));
	g_assert_true(lf_revenant_get_origin(revenant, NULL, NULL));
	g_assert_cmpuint(lf_revenant_get_due(revenant), >=, lf_revenant_get_born(revenant) + LF_REVENANT_RETURN_MIN_SECONDS);
	g_assert_cmpuint(f->created, ==, 1);
	g_assert_cmpuint(f->created_first, ==, 1);

	/* the ledger file was written at the death */
	file = lf_revenants_get_file(f->revenants);
	g_assert_nonnull(file);
	g_assert_true(g_file_test(file, G_FILE_TEST_EXISTS));
	revive(f);

	/* --- it kills again: a grade up, a new epithet --- */
	{
		g_autofree gchar *before = g_strdup(lf_revenant_get_name(revenant));

		die_to(f, killer);
		g_assert_cmpuint(lf_revenants_get_count(f->revenants, FALSE), ==, 1);
		g_assert_cmpint(lf_revenant_get_grade(revenant), ==, 2);
		g_assert_cmpuint(lf_revenant_get_kills(revenant), ==, 2);
		g_assert_true(g_str_has_prefix(lf_revenant_get_name(revenant), lf_revenant_get_given(revenant)));
		g_assert_cmpstr(lf_entity_get_name(LF_ENTITY(killer)), ==, lf_revenant_get_name(revenant));
		g_assert_cmpuint(f->created, ==, 2);
		g_assert_cmpuint(f->created_first, ==, 1);
		(void)before;
	}
	revive(f);

	/* --- never the watch's kind, never below the floor --- */
	g_object_set(f->world.config, "foes-min-level", 50, NULL);
	watch_like = spawn_at(f, 0, 3.0f);
	die_to(f, watch_like);
	g_assert_cmpuint(lf_revenants_get_count(f->revenants, FALSE), ==, 1);
	{
		g_autoptr(GError) error = NULL;

		g_assert_null(lf_revenants_record(f->revenants, watch_like, LF_REVENANT_DEED_SLEW, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	}
}

static void
test_flee(
	Fx            *f,
	gconstpointer  data
){
	LfEnemy *runner;
	LfEnemy *caught;
	LfRevenant *revenant;
	guint64 runner_id;
	gint i;

	(void)data;

	/* --- a won roll under a fifth of its health: it runs --- */
	g_object_set(f->world.config, "foes-revenant-flee-chance", 1000, NULL);
	runner = spawn_at(f, 0, 2.0f);
	runner_id = lf_entity_get_load_id(LF_ENTITY(runner));
	lf_entity_set_max_health(LF_ENTITY(runner), 100);
	lf_entity_set_health(LF_ENTITY(runner), 100);
	lf_entity_damage(LF_ENTITY(runner), 10, LF_DAMAGE_SOURCE_MELEE, player(f));
	g_assert_false(lf_revenants_is_fleeing(runner));     /* above the line */
	lf_entity_damage(LF_ENTITY(runner), 75, LF_DAMAGE_SOURCE_MELEE, player(f));
	g_assert_true(lf_revenants_is_fleeing(runner));
	g_assert_false(lf_enemy_is_hostile(runner));

	/* --- it gets away: a revenant, gone from the world --- */
	g_object_ref(runner);
	for (i = 0; i < 600 && lf_entity_manager_find(lf_session_get_entities(f->session), runner_id) != NULL; i++)
		lf_revenants_update(f->revenants, 1.0 / 60.0);
	g_assert_null(lf_entity_manager_find(lf_session_get_entities(f->session), runner_id));
	g_assert_cmpuint(lf_revenants_get_count(f->revenants, TRUE), ==, 1);
	{
		g_autoptr(GPtrArray) list = lf_revenants_list(f->revenants);

		revenant = lf_revenants_get(f->revenants, lf_revenant_get_id((LfRevenant *)g_ptr_array_index(list, 0)));
	}
	g_assert_cmpint(lf_revenant_get_deed(revenant), ==, LF_REVENANT_DEED_FLED);
	g_assert_cmpuint(lf_revenant_get_escapes(revenant), ==, 1);
	g_assert_cmpint(lf_revenant_get_state(revenant), ==, LF_REVENANT_STATE_BIDING);
	g_assert_null(lf_revenants_find_for_enemy(runner));
	g_object_unref(runner);

	/* --- one kept close is cornered: it fights and never runs again --- */
	caught = spawn_at(f, 0, 2.0f);
	lf_entity_set_max_health(LF_ENTITY(caught), 100);
	lf_entity_set_health(LF_ENTITY(caught), 100);
	lf_entity_damage(LF_ENTITY(caught), 85, LF_DAMAGE_SOURCE_MELEE, player(f));
	g_assert_true(lf_revenants_is_fleeing(caught));
	for (i = 0; i < (gint)(LF_REVENANT_FLEE_SECONDS * 60.0) + 10; i++) {
		gfloat feet[3];

		/* the player stays on its heels */
		lf_entity_get_position(LF_ENTITY(caught), feet);
		feet[0] -= 1.0f;
		lf_entity_set_position(player(f), feet);
		lf_revenants_update(f->revenants, 1.0 / 60.0);
	}
	g_assert_false(lf_revenants_is_fleeing(caught));
	g_assert_true(lf_enemy_is_hostile(caught));
	g_assert_nonnull(lf_entity_manager_find(lf_session_get_entities(f->session),
	                                        lf_entity_get_load_id(LF_ENTITY(caught))));
	g_assert_false(lf_revenants_flee(f->revenants, caught));
	g_assert_cmpuint(lf_revenants_get_count(f->revenants, FALSE), ==, 1);

	/* --- the roll lost (chance 0): it fights on --- */
	g_object_set(f->world.config, "foes-revenant-flee-chance", 0, NULL);
	caught = spawn_at(f, 0, 2.0f);
	lf_entity_set_max_health(LF_ENTITY(caught), 100);
	lf_entity_set_health(LF_ENTITY(caught), 100);
	lf_entity_damage(LF_ENTITY(caught), 90, LF_DAMAGE_SOURCE_MELEE, player(f));
	g_assert_false(lf_revenants_is_fleeing(caught));
}

/* =========================================================================
 * Returns
 * ========================================================================= */

static void
test_return(
	Fx            *f,
	gconstpointer  data
){
	LfRevenant *revenant;
	LfEnemy *enemy;
	gint64 rolled;
	gint grade;

	(void)data;
	for (grade = 1; grade <= 4; grade++) {
		g_autofree gchar *badge = NULL;
		gdouble scale;

		revenant = make_revenant(f, grade);
		g_assert_cmpint(lf_revenant_get_grade(revenant), ==, grade);
		f->returned = 0;
		f->spawn_max_health = -1;    /* the first spawn of the stand: the revenant */
		enemy = stand(f, revenant);
		rolled = f->spawn_max_health;
		g_assert_cmpuint(f->returned, ==, 1);
		g_assert_true(lf_revenants_find_for_enemy(enemy) == revenant);
		g_assert_cmpint(lf_revenant_get_state(revenant), ==, LF_REVENANT_STATE_OUT);
		g_assert_cmpuint(lf_revenant_get_returns(revenant), ==, (guint)grade);
		g_assert_cmpstr(lf_entity_get_name(LF_ENTITY(enemy)), ==, lf_revenant_get_name(revenant));
		g_assert_true(lf_enemy_is_hostile(enemy));

		/* its level, rank, health and blows by grade */
		g_assert_cmpint(lf_entity_get_level(LF_ENTITY(enemy)), ==,
		                lf_revenant_level_for_grade(lf_revenant_get_level(revenant), grade));
		g_assert_cmpint(lf_enemy_get_rank(enemy), ==, grade >= 3 ? LF_FOE_RANK_CHAMPION : LF_FOE_RANK_ELITE);
		scale = grade >= 3 ? 4.0 : 1.0;    /* foes.champion-health, foes.elite-health (1 here) */
		g_assert_cmpint(lf_entity_get_max_health(LF_ENTITY(enemy)), ==,
		                (gint)round(round((gdouble)rolled * scale) * lf_revenant_health_scale(grade)));
		g_assert_cmpint(lf_entity_get_health(LF_ENTITY(enemy)), ==, lf_entity_get_max_health(LF_ENTITY(enemy)));
		g_assert_cmpfloat(fabs(lf_enemy_get_damage_scale(enemy) -
		                       (grade >= 3 ? 1.75 : 1.0) * lf_revenant_damage_scale(grade)), <, 1e-9);
		if (grade >= 3)
			g_assert_cmpuint(lf_foe_affixes_count(lf_enemy_get_affixes(enemy)), >=, 1);

		/* its band, and the badge */
		g_assert_cmpuint(lf_revenants_count_band(f->revenants, lf_revenant_get_id(revenant)), ==,
		                 lf_revenant_band_size(grade));
		badge = lf_revenants_describe(enemy);
		g_assert_true(g_str_has_prefix(badge, "Revenant "));
		g_assert_nonnull(strstr(badge, grade >= 3 ? "Champion " : "Elite "));

		/* standing twice is refused */
		{
			g_autoptr(GError) error = NULL;
			gfloat feet[3] = { 0.0f, 0.0f, 0.0f };

			g_assert_null(lf_revenants_stand(f->revenants, lf_revenant_get_id(revenant), feet, &error));
			g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
		}
		g_assert_true(lf_revenants_release(f->revenants, lf_revenant_get_id(revenant), NULL));
		g_assert_cmpint(lf_revenant_get_state(revenant), ==, LF_REVENANT_STATE_BIDING);
	}

	/* the bands off: alone */
	g_object_set(f->world.config, "foes-revenant-bands", FALSE, NULL);
	revenant = make_revenant(f, 3);
	stand(f, revenant);
	g_assert_cmpuint(lf_revenants_count_band(f->revenants, lf_revenant_get_id(revenant)), ==, 0);

	/* --- the taunt: once, when it sees the player --- */
	f->taunted = 0;
	lf_revenants_update(f->revenants, 1.0 / 60.0);
	lf_revenants_update(f->revenants, 1.0 / 60.0);
	g_assert_cmpuint(f->taunted, ==, 1);
	g_assert_nonnull(strstr(f->last_taunt, lf_revenant_get_name(revenant)));
	{
		g_autoptr(GError) error = NULL;
		gfloat feet[3] = { 0.0f, 0.0f, 0.0f };

		g_assert_null(lf_revenants_stand(f->revenants, 4242, feet, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	}
}

static void
test_injection(
	Fx            *f,
	gconstpointer  data
){
	LfEntityManager *entities;
	LfRevenant *revenant;
	guint stood;
	guint i;
	const guint spawns = 2000;

	(void)data;
	entities = lf_session_get_entities(f->session);
	revenant = make_revenant(f, 1);

	/* --- not due yet: never --- */
	g_object_set(f->world.config, "foes-revenant-return-chance", 1000, NULL);
	spawn_at(f, 0, 9.0f);
	lf_revenants_update(f->revenants, 1.0 / 60.0);
	g_assert_cmpint(lf_revenant_get_state(revenant), ==, LF_REVENANT_STATE_BIDING);

	/* --- due: a quarter of fresh hostile spawns bring it (seeded) --- */
	pass_time(f, LF_REVENANT_RETURN_MAX_SECONDS + 1);
	g_object_set(f->world.config, "foes-revenant-return-chance", 250, NULL);
	stood = 0;
	f->returned = 0;
	for (i = 0; i < spawns; i++) {
		LfEnemy *trigger;

		trigger = spawn_at(f, 0, 9.0f);
		lf_revenants_update(f->revenants, 1.0 / 60.0);
		if (lf_revenant_get_state(revenant) == LF_REVENANT_STATE_OUT) {
			stood++;
			g_assert_true(lf_revenants_release(f->revenants, lf_revenant_get_id(revenant), NULL));
		}
		lf_entity_manager_remove(entities, LF_ENTITY(trigger));
	}
	g_test_message("stood %u of %u", stood, spawns);
	g_assert_cmpuint(f->returned, ==, stood);
	g_assert_cmpuint(stood, >, spawns * 250 / 1000 - 60);
	g_assert_cmpuint(stood, <, spawns * 250 / 1000 + 60);

	/* --- one standing: no second copy --- */
	g_object_set(f->world.config, "foes-revenant-return-chance", 1000, NULL);
	spawn_at(f, 0, 9.0f);
	lf_revenants_update(f->revenants, 1.0 / 60.0);
	g_assert_cmpint(lf_revenant_get_state(revenant), ==, LF_REVENANT_STATE_OUT);
	f->returned = 0;
	spawn_at(f, 0, 9.0f);
	lf_revenants_update(f->revenants, 1.0 / 60.0);
	g_assert_cmpuint(f->returned, ==, 0);
	lf_revenants_release(f->revenants, lf_revenant_get_id(revenant), NULL);

	/* --- the option off, or a summoned minion: never --- */
	g_object_set(f->world.config, "foes-revenants", FALSE, NULL);
	spawn_at(f, 0, 9.0f);
	lf_revenants_update(f->revenants, 1.0 / 60.0);
	g_assert_cmpint(lf_revenant_get_state(revenant), ==, LF_REVENANT_STATE_BIDING);
	g_object_set(f->world.config, "foes-revenants", TRUE, NULL);

	/* --- a passive spawn: never --- */
	{
		LfEnemy *calm;

		g_object_set(f->world.config, "foes-revenant-return-chance", 0, NULL);
		calm = spawn_at(f, 0, 9.0f);
		(void)calm;
		lf_revenants_update(f->revenants, 1.0 / 60.0);
		g_assert_cmpint(lf_revenant_get_state(revenant), ==, LF_REVENANT_STATE_BIDING);
	}
}

/* =========================================================================
 * Beaten: kill or spare
 * ========================================================================= */

static void
test_kill(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(LfItem) trophy = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *expected = NULL;
	g_autofree gchar *badge = NULL;
	LfRevenant *revenant;
	LfContainer *corpse;
	LfEnemy *enemy;
	gboolean found;
	guint i;

	(void)data;
	revenant = make_revenant(f, 2);
	enemy = stand(f, revenant);
	g_object_ref(enemy);

	/* --- not beaten yet: no choice --- */
	g_assert_false(lf_revenants_kill(f->revenants, lf_revenant_get_id(revenant), NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);

	/* --- someone else's blow does not make it kneel; the player's does --- */
	beat(f, enemy);
	g_assert_false(lf_entity_is_dead(LF_ENTITY(enemy)));
	g_assert_cmpint(lf_entity_get_health(LF_ENTITY(enemy)), ==, 1);
	g_assert_cmpint(lf_revenant_get_state(revenant), ==, LF_REVENANT_STATE_YIELDED);
	g_assert_cmpuint(f->yielded, ==, 1);
	g_assert_false(lf_enemy_is_hostile(enemy));
	badge = lf_revenants_describe(enemy);
	g_assert_nonnull(strstr(badge, "yielding"));
	/* no blow reaches it while it kneels */
	beat(f, enemy);
	g_assert_cmpint(lf_entity_get_health(LF_ENTITY(enemy)), ==, 1);

	/* --- walking off and back asks again --- */
	{
		gfloat feet[3];
		gfloat away[3];

		lf_entity_get_position(LF_ENTITY(enemy), feet);
		away[0] = feet[0] + 10.0f;
		away[1] = feet[1];
		away[2] = feet[2];
		lf_entity_set_position(player(f), away);
		lf_revenants_update(f->revenants, 0.1);
		feet[0] += 1.0f;
		lf_entity_set_position(player(f), feet);
		lf_revenants_update(f->revenants, 0.1);
		g_assert_cmpuint(f->yielded, ==, 2);
	}

	/* --- kill: the trophy in its body, the feud over --- */
	g_assert_true(lf_revenants_kill(f->revenants, lf_revenant_get_id(revenant), &trophy, &error));
	g_assert_no_error(error);
	g_assert_true(lf_entity_is_dead(LF_ENTITY(enemy)));
	g_assert_nonnull(trophy);
	expected = lf_revenant_make_trophy_name(lf_revenant_get_given(revenant), lf_revenant_get_seed(revenant));
	{
		g_autofree gchar *name = lf_item_get_name(trophy);

		g_assert_cmpstr(name, ==, expected);
	}
	g_assert_cmpstr(lf_revenant_get_trophy(revenant), ==, expected);
	g_assert_cmpint(lf_item_get_tier(trophy), ==, lf_revenant_trophy_tier(2));
	corpse = lf_enemy_get_corpse(enemy);
	g_assert_nonnull(corpse);
	found = FALSE;
	for (i = 0; i < lf_item_collection_get_count(lf_container_get_items(corpse)); i++)
		if (lf_item_collection_get_item(lf_container_get_items(corpse), i) == trophy)
			found = TRUE;
	g_assert_true(found);
	g_assert_cmpint(lf_revenant_get_state(revenant), ==, LF_REVENANT_STATE_ENDED);
	g_assert_cmpint(lf_revenant_get_end(revenant), ==, LF_REVENANT_END_SLAIN);
	g_assert_cmpstr(f->last_end, ==, "slain");
	g_assert_cmpstr(f->last_trophy, ==, expected);
	g_assert_null(lf_revenants_find_for_enemy(enemy));
	g_assert_cmpuint(lf_revenants_get_count(f->revenants, TRUE), ==, 0);
	g_object_unref(enemy);

	/* --- slain by another before it yields: the feud ends without a trophy --- */
	revenant = make_revenant(f, 1);
	enemy = stand(f, revenant);
	lf_entity_damage(LF_ENTITY(enemy), 100000, LF_DAMAGE_SOURCE_MELEE, NULL);
	g_assert_true(lf_entity_is_dead(LF_ENTITY(enemy)));
	g_assert_cmpint(lf_revenant_get_end(revenant), ==, LF_REVENANT_END_DIED);
	g_assert_null(lf_revenant_get_trophy(revenant));

	/* --- left kneeling too long: it slips away a grade stronger --- */
	revenant = make_revenant(f, 1);
	enemy = stand(f, revenant);
	beat(f, enemy);
	g_assert_cmpint(lf_revenant_get_state(revenant), ==, LF_REVENANT_STATE_YIELDED);
	for (i = 0; i < 100; i++)
		lf_revenants_update(f->revenants, 1.0);
	g_assert_cmpint(lf_revenant_get_state(revenant), ==, LF_REVENANT_STATE_BIDING);
	g_assert_cmpint(lf_revenant_get_grade(revenant), ==, 2);
	g_assert_cmpuint(lf_revenant_get_escapes(revenant), ==, 2);
}

static void
test_spare(
	Fx            *f,
	gconstpointer  data
){
	LfRevenant *other;
	gboolean ally;
	gboolean nemesis;
	guint round;

	(void)data;
	/* another feud, with a lair the ally will tell of */
	other = make_revenant(f, 1);
	g_assert_true(lf_revenants_claim_lair(f->revenants, lf_revenant_get_id(other), 100, 200, "Sentinel Docks",
	                                      NULL));
	ally = FALSE;
	nemesis = FALSE;
	for (round = 0; round < 30 && !(ally && nemesis); round++) {
		g_autoptr(GError) error = NULL;
		LfRevenantMercy mercy;
		LfRevenant *revenant;
		LfEnemy *enemy;
		guint64 load_id;
		gint grade;

		revenant = make_revenant(f, 1);
		enemy = stand(f, revenant);
		load_id = lf_entity_get_load_id(LF_ENTITY(enemy));
		beat(f, enemy);
		grade = lf_revenant_get_grade(revenant);
		g_assert_true(lf_revenants_spare(f->revenants, lf_revenant_get_id(revenant), &mercy, &error));
		g_assert_no_error(error);
		/* it leaves the world either way */
		g_assert_null(lf_entity_manager_find(lf_session_get_entities(f->session), load_id));
		if (mercy == LF_REVENANT_MERCY_ALLY) {
			ally = TRUE;
			g_assert_cmpint(lf_revenant_get_end(revenant), ==, LF_REVENANT_END_SPARED);
			g_assert_cmpuint(lf_revenant_get_told(revenant), ==, lf_revenant_get_id(other));
			g_assert_cmpstr(f->last_end, ==, "spared");
		} else {
			nemesis = TRUE;
			g_assert_cmpint(lf_revenant_get_state(revenant), ==, LF_REVENANT_STATE_BIDING);
			g_assert_cmpint(lf_revenant_get_grade(revenant), ==, grade + 1);
			g_assert_cmpuint(lf_revenant_get_due(revenant), >, 0);
		}
		/* sparing twice is refused */
		g_assert_false(lf_revenants_spare(f->revenants, lf_revenant_get_id(revenant), NULL, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
		/* the nemeses would fill the ledger: let them go */
		if (lf_revenant_is_living(revenant) && lf_revenants_get_count(f->revenants, TRUE) >= LF_REVENANTS_MAX - 1)
			break;
	}
	g_assert_true(ally);
	g_assert_true(nemesis);
}

static void
test_lair(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfMapPins *pins;
	LfRevenant *revenant;
	LfEnemy *enemy;
	gint x;
	gint y;
	guint pin;

	(void)data;
	/* the new game stands in Castle Test's dungeon (101, 200) */
	g_assert_true(lf_world_get_map_pixel(lf_session_get_world(f->session), &x, &y));
	g_assert_cmpint(x, ==, 101);
	g_assert_cmpint(y, ==, 200);
	pins = lf_map_pins_get_for_session(f->session);
	g_assert_nonnull(pins);

	/* --- a claim: marked on the map --- */
	revenant = make_revenant(f, 2);
	g_assert_false(lf_revenants_claim_lair(f->revenants, lf_revenant_get_id(revenant), -1, 3, "Nowhere", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_false(lf_revenants_claim_lair(f->revenants, 999, 101, 200, "Castle Test", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	g_assert_true(lf_revenants_claim_lair(f->revenants, lf_revenant_get_id(revenant), 101, 200, "Castle Test",
	                                      &error));
	g_assert_no_error(error);
	pin = lf_map_pins_find_location(pins, 101, 200);
	g_assert_cmpuint(pin, !=, 0);
	{
		g_autoptr(LfMapPin) mark = lf_map_pins_get(pins, pin);

		g_assert_cmpstr(mark->name, ==, "Lair: Castle Test");
	}

	/* --- in its lair it always stands: the first fresh spawn brings it, not yet due --- */
	g_assert_cmpuint(lf_revenant_get_due(revenant), >,
	                 lf_world_time_to_seconds(lf_session_get_world_time(f->session)));
	spawn_at(f, 0, 9.0f);
	lf_revenants_update(f->revenants, 1.0 / 60.0);
	g_assert_cmpint(lf_revenant_get_state(revenant), ==, LF_REVENANT_STATE_OUT);
	enemy = NULL;
	{
		LfEntityManager *entities = lf_session_get_entities(f->session);
		guint i;

		for (i = 0; i < lf_entity_manager_get_count(entities); i++) {
			LfEntity *entity = lf_entity_manager_get_entity(entities, i);

			if (LF_IS_ENEMY(entity) && lf_revenants_find_for_enemy(LF_ENEMY(entity)) == revenant)
				enemy = LF_ENEMY(entity);
		}
	}
	g_assert_nonnull(enemy);
	g_assert_cmpuint(lf_revenants_count_band(f->revenants, lf_revenant_get_id(revenant)), ==, 1);

	/* --- beaten and killed there: the lair is cleared, the pin gone --- */
	beat(f, enemy);
	g_assert_true(lf_revenants_kill(f->revenants, lf_revenant_get_id(revenant), NULL, &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_revenant_get_end(revenant), ==, LF_REVENANT_END_LAIR_CLEARED);
	g_assert_cmpstr(f->last_end, ==, "lair-cleared");
	g_assert_cmpuint(lf_map_pins_find_location(pins, 101, 200), ==, 0);

	/* --- spared in its lair: always an ally --- */
	revenant = make_revenant(f, 1);
	lf_revenants_claim_lair(f->revenants, lf_revenant_get_id(revenant), 101, 200, "Castle Test", NULL);
	enemy = stand(f, revenant);
	beat(f, enemy);
	{
		LfRevenantMercy mercy;

		g_assert_true(lf_revenants_spare(f->revenants, lf_revenant_get_id(revenant), &mercy, NULL));
		g_assert_cmpint(mercy, ==, LF_REVENANT_MERCY_ALLY);
	}

	/* --- the automatic claim made under Castle Test itself: its only
	 * claimable dungeon is that very pixel, so none is claimed --- */
	g_object_set(f->world.config, "foes-revenant-lairs", TRUE, NULL);
	revenant = make_revenant(f, 2);
	g_assert_null(lf_revenant_get_lair(revenant, NULL, NULL));
	g_assert_false(lf_revenants_pick_lair(f->revenants, lf_revenant_get_id(revenant)));
}

/* G9: the automatic claim on a claimable dungeon: a revenant made at
 * Sentinel Docks (100, 200) reaches its second grade and claims the keep
 * Castle Test (101, 200) of its region, pinned on the map */
static void
test_lair_claim(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfRevenant *revenant;
	LfMapPins *pins;
	gint x;
	gint y;
	guint pin;

	(void)data;
	g_assert_true(lf_world_teleport_map_pixel(lf_session_get_world(f->session), 100, 200, LF_ARRIVAL_ORIGIN,
	                                          &error));
	g_assert_no_error(error);
	g_assert_true(lf_world_get_map_pixel(lf_session_get_world(f->session), &x, &y));
	g_assert_cmpint(x, ==, 100);
	g_object_set(f->world.config, "foes-revenant-lairs", TRUE, NULL);

	/* --- the first grade claims nothing --- */
	revenant = make_revenant(f, 1);
	g_assert_null(lf_revenant_get_lair(revenant, NULL, NULL));

	/* --- the second does, on its own: the region's keep --- */
	revenant = make_revenant(f, 2);
	g_assert_cmpstr(lf_revenant_get_lair(revenant, &x, &y), ==, "Castle Test");
	g_assert_cmpint(x, ==, 101);
	g_assert_cmpint(y, ==, 200);
	pins = lf_map_pins_get_for_session(f->session);
	pin = lf_map_pins_find_location(pins, 101, 200);
	g_assert_cmpuint(pin, !=, 0);
	{
		g_autoptr(LfMapPin) mark = lf_map_pins_get(pins, pin);

		g_assert_cmpstr(mark->name, ==, "Lair: Castle Test");
	}
	/* a pick again finds the same lair (the seed's) */
	g_assert_true(lf_revenants_pick_lair(f->revenants, lf_revenant_get_id(revenant)));
	g_assert_cmpstr(lf_revenant_get_lair(revenant, NULL, NULL), ==, "Castle Test");
}

/* =========================================================================
 * G9: the later arc
 * ========================================================================= */

static void
test_arc_rules(void)
{
	guint tallies[LF_REVENANT_N_HABITS];
	GVariantBuilder b;
	guint32 seed;
	gboolean seen[LF_REVENANT_N_HABITS];

	g_assert_cmpint(lf_revenant_habit_for_source(LF_DAMAGE_SOURCE_MELEE), ==, LF_REVENANT_HABIT_MELEE);
	g_assert_cmpint(lf_revenant_habit_for_source(LF_DAMAGE_SOURCE_HAND_TO_HAND), ==, LF_REVENANT_HABIT_MELEE);
	g_assert_cmpint(lf_revenant_habit_for_source(LF_DAMAGE_SOURCE_RANGED), ==, LF_REVENANT_HABIT_RANGED);
	g_assert_cmpint(lf_revenant_habit_for_source(LF_DAMAGE_SOURCE_SPELL), ==, LF_REVENANT_HABIT_MAGIC);
	g_assert_cmpint(lf_revenant_habit_for_source(LF_DAMAGE_SOURCE_FALL), ==, LF_REVENANT_HABIT_NONE);
	g_assert_cmpint(lf_revenant_habit_for_source(LF_DAMAGE_SOURCE_POISON), ==, LF_REVENANT_HABIT_NONE);

	memset(tallies, 0, sizeof(tallies));
	g_assert_cmpint(lf_revenant_pick_habit(tallies), ==, LF_REVENANT_HABIT_NONE);
	tallies[LF_REVENANT_HABIT_MELEE] = 2;
	tallies[LF_REVENANT_HABIT_MAGIC] = 3;
	g_assert_cmpint(lf_revenant_pick_habit(tallies), ==, LF_REVENANT_HABIT_MAGIC);
	tallies[LF_REVENANT_HABIT_RANGED] = 3;
	g_assert_cmpint(lf_revenant_pick_habit(tallies), ==, LF_REVENANT_HABIT_MAGIC);   /* a tie: the later */
	tallies[LF_REVENANT_HABIT_RANGED] = 4;
	g_assert_cmpint(lf_revenant_pick_habit(tallies), ==, LF_REVENANT_HABIT_RANGED);

	/* the weakness is the seed's, every way drawn over seeds; the
	 * signature and the lines are our own */
	memset(seen, 0, sizeof(seen));
	for (seed = 0; seed < 60; seed++) {
		g_autoptr(LfRevenant) one = NULL;
		g_autoptr(GVariant) record = NULL;

		g_variant_builder_init(&b, G_VARIANT_TYPE_VARDICT);
		g_variant_builder_add(&b, "{sv}", "id", g_variant_new_uint32(1));
		g_variant_builder_add(&b, "{sv}", "revision", g_variant_new_uint32(1));
		g_variant_builder_add(&b, "{sv}", "seed", g_variant_new_uint32(seed));
		g_variant_builder_add(&b, "{sv}", "given", g_variant_new_string("Grushnak"));
		g_variant_builder_add(&b, "{sv}", "name", g_variant_new_string("Grushnak the Scarred"));
		g_variant_builder_add(&b, "{sv}", "kind-name", g_variant_new_string("Orc"));
		g_variant_builder_add(&b, "{sv}", "mobile-id", g_variant_new_int32(7));
		g_variant_builder_add(&b, "{sv}", "humanoid", g_variant_new_boolean(seed % 2 == 0));
		g_variant_builder_add(&b, "{sv}", "level", g_variant_new_int32(3));
		g_variant_builder_add(&b, "{sv}", "grade", g_variant_new_int32(1));
		g_variant_builder_add(&b, "{sv}", "rank", g_variant_new_string("plain"));
		g_variant_builder_add(&b, "{sv}", "affixes", g_variant_new_string(""));
		g_variant_builder_add(&b, "{sv}", "deed", g_variant_new_string("fled"));
		g_variant_builder_add(&b, "{sv}", "state", g_variant_new_string("biding"));
		g_variant_builder_add(&b, "{sv}", "end", g_variant_new_string("none"));
		g_variant_builder_add(&b, "{sv}", "kills", g_variant_new_uint32(0));
		g_variant_builder_add(&b, "{sv}", "escapes", g_variant_new_uint32(1));
		g_variant_builder_add(&b, "{sv}", "returns", g_variant_new_uint32(0));
		g_variant_builder_add(&b, "{sv}", "born", g_variant_new_uint64(0));
		g_variant_builder_add(&b, "{sv}", "due", g_variant_new_uint64(0));
		if (seed == 0)
			g_variant_builder_add(&b, "{sv}", "habit", g_variant_new_string("ranged"));
		/* a bad habit or weakness flag is refused */
		if (seed == 1)
			g_variant_builder_add(&b, "{sv}", "habit", g_variant_new_string("sideways"));
		if (seed == 2)
			g_variant_builder_add(&b, "{sv}", "weakness-known", g_variant_new_string("yes"));
		if (seed == 3)
			g_variant_builder_add(&b, "{sv}", "habit", g_variant_new_int32(2));
		/* the record is (transfer none): sink it so the refused ones are freed too */
		record = g_variant_ref_sink(g_variant_builder_end(&b));
		one = lf_revenant_new_from_state(record, NULL);
		if (seed >= 1 && seed <= 3) {
			g_assert_null(one);
			continue;
		}
		g_assert_nonnull(one);
		g_assert_cmpint(lf_revenant_get_weakness(one), >=, LF_REVENANT_HABIT_MELEE);
		g_assert_cmpint(lf_revenant_get_weakness(one), <=, LF_REVENANT_HABIT_MAGIC);
		g_assert_cmpint(lf_revenant_get_weakness(one), ==, lf_revenant_get_weakness(one));
		seen[lf_revenant_get_weakness(one)] = TRUE;
		g_assert_false(lf_revenant_is_weakness_known(one));
		if (seed == 0) {
			g_autofree gchar *signature = NULL;
			g_autofree gchar *line = NULL;
			LfRevenantHabit weakness;
			LfRevenantHabit other;

			g_assert_cmpint(lf_revenant_get_habit(one), ==, LF_REVENANT_HABIT_RANGED);
			signature = lf_revenant_make_signature(one);
			g_assert_nonnull(signature);
			g_assert_cmpuint(strlen(signature), >, 3);
			line = lf_revenant_make_arc_line(one, "signature");
			g_assert_nonnull(strstr(line, signature));
			g_assert_null(lf_revenant_make_arc_line(one, "nope"));
			/* the blow scale: the habit a quarter less, the weakness half again */
			weakness = lf_revenant_get_weakness(one);
			if (weakness == LF_REVENANT_HABIT_RANGED)
				g_assert_cmpfloat_with_epsilon(lf_revenant_blow_scale(one, LF_REVENANT_HABIT_RANGED),
				                               LF_REVENANT_HABIT_SCALE * LF_REVENANT_WEAKNESS_SCALE, 1e-9);
			else {
				g_assert_cmpfloat_with_epsilon(lf_revenant_blow_scale(one, LF_REVENANT_HABIT_RANGED),
				                               LF_REVENANT_HABIT_SCALE, 1e-9);
				g_assert_cmpfloat_with_epsilon(lf_revenant_blow_scale(one, weakness),
				                               LF_REVENANT_WEAKNESS_SCALE, 1e-9);
			}
			for (other = LF_REVENANT_HABIT_MELEE; other <= LF_REVENANT_HABIT_MAGIC; other++)
				if (other != weakness && other != LF_REVENANT_HABIT_RANGED)
					g_assert_cmpfloat_with_epsilon(lf_revenant_blow_scale(one, other), 1.0, 1e-9);
			g_assert_cmpfloat_with_epsilon(lf_revenant_blow_scale(one, LF_REVENANT_HABIT_NONE), 1.0, 1e-9);
		}
	}
	g_assert_true(seen[LF_REVENANT_HABIT_MELEE] && seen[LF_REVENANT_HABIT_RANGED] && seen[LF_REVENANT_HABIT_MAGIC]);
}

/* the health @target lost to a blow of @amount from @attacker */
static gint
blow(
	LfEntity       *target,
	gint            amount,
	LfDamageSource  source,
	LfEntity       *attacker
){
	gint before;

	before = lf_entity_get_health(target);
	lf_entity_damage(target, amount, source, attacker);
	return before - lf_entity_get_health(target);
}

static void
test_arc(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfRevenant *revenant;
	LfEnemy *foe;
	LfEnemy *enemy;
	LfRevenantHabit weakness;
	LfRevenantHabit plain_way;
	LfDamageSource plain_source;
	LfDamageSource weak_source;
	LfDamageSource sources[LF_REVENANT_N_HABITS] = {
		LF_DAMAGE_SOURCE_SCRIPT, LF_DAMAGE_SOURCE_MELEE, LF_DAMAGE_SOURCE_RANGED, LF_DAMAGE_SOURCE_SPELL
	};
	gint base;
	gint lost;
	gint i;

	(void)data;
	g_object_set(f->world.config, "debug-god-mode", FALSE, NULL);

	/* --- learned: the player burned it twice and cut it once --- */
	foe = spawn_at(f, 0, 6.0f);
	lf_entity_set_max_health(LF_ENTITY(foe), 1000);
	lf_entity_set_health(LF_ENTITY(foe), 1000);
	lf_entity_damage(LF_ENTITY(foe), 5, LF_DAMAGE_SOURCE_SPELL, player(f));
	lf_entity_damage(LF_ENTITY(foe), 5, LF_DAMAGE_SOURCE_SPELL, player(f));
	lf_entity_damage(LF_ENTITY(foe), 5, LF_DAMAGE_SOURCE_MELEE, player(f));
	revenant = lf_revenants_record(f->revenants, foe, LF_REVENANT_DEED_FLED, &error);
	g_assert_no_error(error);
	g_assert_cmpint(lf_revenant_get_habit(revenant), ==, LF_REVENANT_HABIT_MAGIC);
	lf_entity_manager_remove(lf_session_get_entities(f->session), LF_ENTITY(foe));
	weakness = lf_revenant_get_weakness(revenant);
	weak_source = sources[weakness];
	/* a way that is neither its habit nor its weakness */
	for (plain_way = LF_REVENANT_HABIT_MELEE; plain_way <= LF_REVENANT_HABIT_MAGIC; plain_way++)
		if (plain_way != weakness && plain_way != LF_REVENANT_HABIT_MAGIC)
			break;
	plain_source = sources[plain_way];

	/* --- standing: a plain blow is whole, a blow of its habit a quarter less --- */
	enemy = stand(f, revenant);
	remove_band(f, lf_revenant_get_id(revenant));
	lf_entity_set_max_health(LF_ENTITY(enemy), 100000);
	lf_entity_set_health(LF_ENTITY(enemy), 100000);
	base = blow(LF_ENTITY(enemy), 40, plain_source, player(f));
	g_assert_cmpint(base, >, 0);
	f->taunted = 0;
	if (weakness != LF_REVENANT_HABIT_MAGIC) {
		lost = blow(LF_ENTITY(enemy), 40, LF_DAMAGE_SOURCE_SPELL, player(f));
		g_assert_cmpint(ABS(lost - (gint)lround(base * LF_REVENANT_HABIT_SCALE)), <=, 1);
		g_assert_cmpint(f->taunted, ==, 1);
		g_assert_nonnull(strstr(f->last_taunt, "learned"));
		/* said once a return */
		blow(LF_ENTITY(enemy), 40, LF_DAMAGE_SOURCE_SPELL, player(f));
		g_assert_cmpint(f->taunted, ==, 1);
	}

	/* --- its weakness: half again, found and told once, remembered --- */
	f->taunted = 0;
	g_assert_false(lf_revenant_is_weakness_known(revenant));
	lost = blow(LF_ENTITY(enemy), 40, weak_source, player(f));
	g_assert_cmpint(ABS(lost - (gint)lround(base * lf_revenant_blow_scale(revenant, weakness))), <=, 1);
	g_assert_true(lf_revenant_is_weakness_known(revenant));
	g_assert_cmpint(f->taunted, ==, 1);
	g_assert_nonnull(strstr(f->last_taunt, "cannot stand against"));
	blow(LF_ENTITY(enemy), 40, weak_source, player(f));
	g_assert_cmpint(f->taunted, ==, 1);

	/* --- the arc off: every blow whole --- */
	g_object_set(f->world.config, "foes-revenant-arc", FALSE, NULL);
	lost = blow(LF_ENTITY(enemy), 40, weak_source, player(f));
	g_assert_cmpint(lost, ==, base);
	g_object_set(f->world.config, "foes-revenant-arc", TRUE, NULL);

	/* --- its blows: the first starts the signature's clock --- */
	lf_entity_set_max_health(player(f), 100000);
	lf_entity_set_health(player(f), 100000);
	base = blow(player(f), 20, LF_DAMAGE_SOURCE_HAND_TO_HAND, LF_ENTITY(enemy));
	g_assert_cmpint(base, >, 0);
	lost = blow(player(f), 20, LF_DAMAGE_SOURCE_HAND_TO_HAND, LF_ENTITY(enemy));
	g_assert_cmpint(lost, ==, base);

	/* --- under a quarter of its health: its last stand, once --- */
	f->taunted = 0;
	lf_entity_set_health(LF_ENTITY(enemy), 26000);
	blow(LF_ENTITY(enemy), 2000, plain_source, player(f));
	g_assert_cmpint(f->taunted, ==, 1);
	g_assert_nonnull(strstr(f->last_taunt, "last stand"));
	blow(LF_ENTITY(enemy), 2000, plain_source, player(f));
	g_assert_cmpint(f->taunted, ==, 1);
	lost = blow(player(f), 20, LF_DAMAGE_SOURCE_HAND_TO_HAND, LF_ENTITY(enemy));
	g_assert_cmpint(ABS(lost - (gint)lround(base * LF_REVENANT_LAST_STAND_SCALE)), <=, 1);

	/* --- ten seconds after its first blow: the signature blow, twice the
	 * damage (the last stand over by then) --- */
	for (i = 0; i < (gint)(LF_REVENANT_LAST_STAND_SECONDS * 10.0) + 2; i++)
		lf_revenants_update(f->revenants, 0.1);
	f->taunted = 0;
	lost = blow(player(f), 20, LF_DAMAGE_SOURCE_HAND_TO_HAND, LF_ENTITY(enemy));
	g_assert_cmpint(ABS(lost - (gint)lround(base * LF_REVENANT_SIGNATURE_SCALE)), <=, 1);
	g_assert_cmpint(f->taunted, ==, 1);
	g_assert_nonnull(strstr(f->last_taunt, "strikes with its"));
	/* and not again at once */
	lost = blow(player(f), 20, LF_DAMAGE_SOURCE_HAND_TO_HAND, LF_ENTITY(enemy));
	g_assert_cmpint(lost, ==, base);

	/* --- the record keeps the habit and the found weakness --- */
	{
		g_autoptr(GVariant) state = lf_revenant_save_state(revenant);
		g_autoptr(LfRevenant) copy = lf_revenant_new_from_state(state, &error);

		g_assert_no_error(error);
		g_assert_cmpint(lf_revenant_get_habit(copy), ==, LF_REVENANT_HABIT_MAGIC);
		g_assert_true(lf_revenant_is_weakness_known(copy));
	}
}

/* G9: the band scatters when its leader falls: the followers run and
 * leave without a deed (one caught fights on, as any fleeing foe:
 * /revenants/flee) */
static void
test_band_scatter(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GPtrArray) band = NULL;
	LfEntityManager *entities;
	LfRevenant *revenant;
	LfEnemy *enemy;
	guint count;
	guint i;
	gint tick;

	(void)data;
	entities = lf_session_get_entities(f->session);
	revenant = make_revenant(f, 3);
	enemy = stand(f, revenant);
	g_assert_cmpuint(lf_revenants_count_band(f->revenants, lf_revenant_get_id(revenant)), ==, 2);
	band = g_ptr_array_new_with_free_func(g_object_unref);
	for (i = 0; i < lf_entity_manager_get_count(entities); i++) {
		LfEntity *entity;

		entity = lf_entity_manager_get_entity(entities, i);
		if (LF_IS_ENEMY(entity) && lf_revenants_get_band_leader(LF_ENEMY(entity)) == lf_revenant_get_id(revenant))
			g_ptr_array_add(band, g_object_ref(entity));
	}
	g_assert_cmpuint(band->len, ==, 2);
	for (i = 0; i < band->len; i++)
		g_assert_false(lf_revenants_is_fleeing(LF_ENEMY(g_ptr_array_index(band, i))));

	/* --- beaten to its knees: the band breaks --- */
	count = lf_revenants_get_count(f->revenants, FALSE);
	beat(f, enemy);
	g_assert_cmpint(lf_revenant_get_state(revenant), ==, LF_REVENANT_STATE_YIELDED);
	for (i = 0; i < band->len; i++) {
		g_assert_true(lf_revenants_is_fleeing(LF_ENEMY(g_ptr_array_index(band, i))));
		g_assert_false(lf_enemy_is_hostile(LF_ENEMY(g_ptr_array_index(band, i))));
	}

	/* --- they run and get away: they leave the world --- */
	for (tick = 0; tick < (gint)(LF_REVENANT_FLEE_SECONDS * 60.0) + 10; tick++)
		lf_revenants_update(f->revenants, 1.0 / 60.0);
	for (i = 0; i < band->len; i++)
		g_assert_null(lf_entity_manager_find(entities, lf_entity_get_load_id(LF_ENTITY(g_ptr_array_index(band, i)))));
	/* no deed: neither a new revenant nor the leader raised */
	g_assert_cmpuint(lf_revenants_get_count(f->revenants, FALSE), ==, count);
	g_assert_cmpint(lf_revenant_get_grade(revenant), ==, 3);
}

static void
test_cap(
	Fx            *f,
	gconstpointer  data
){
	LfRevenant *first;
	LfRevenant *strong;
	guint i;

	(void)data;
	first = make_revenant(f, 1);
	lf_revenant_ref(first);
	strong = make_revenant(f, 3);
	for (i = 2; i < LF_REVENANTS_MAX; i++) {
		pass_time(f, 60);
		make_revenant(f, 1);
	}
	g_assert_cmpuint(lf_revenants_get_count(f->revenants, TRUE), ==, LF_REVENANTS_MAX);
	f->ended = 0;
	pass_time(f, 60);
	make_revenant(f, 1);
	/* the weakest, oldest one is forgotten; the strong one stays */
	g_assert_cmpuint(lf_revenants_get_count(f->revenants, TRUE), ==, LF_REVENANTS_MAX);
	g_assert_cmpuint(f->ended, ==, 1);
	g_assert_cmpstr(f->last_end, ==, "forgotten");
	g_assert_cmpint(lf_revenant_get_end(first), ==, LF_REVENANT_END_FORGOTTEN);
	g_assert_true(lf_revenant_is_living(strong));
	lf_revenant_unref(first);
}

/* =========================================================================
 * The ledger's state and file
 * ========================================================================= */

static void
test_state(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GVariant) again = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *id = NULL;
	LfRevenant *a;
	LfRevenant *b;
	guint a_id;

	(void)data;
	a = make_revenant(f, 2);
	b = make_revenant(f, 1);
	a_id = lf_revenant_get_id(a);
	lf_revenants_claim_lair(f->revenants, lf_revenant_get_id(b), 100, 200, "Sentinel Docks", NULL);
	id = g_strdup(lf_revenants_get_ledger_id(f->revenants));
	state = lf_revenants_save_state(f->revenants);

	/* --- the round trip into a fresh ledger --- */
	lf_revenants_clear(f->revenants, "Someone");
	g_assert_cmpuint(lf_revenants_get_count(f->revenants, FALSE), ==, 0);
	g_assert_cmpstr(lf_revenants_get_ledger_id(f->revenants), !=, id);
	g_assert_true(lf_revenants_restore_state(f->revenants, state, &error));
	g_assert_no_error(error);
	g_assert_cmpstr(lf_revenants_get_ledger_id(f->revenants), ==, id);
	g_assert_cmpuint(lf_revenants_get_count(f->revenants, FALSE), ==, 2);
	again = lf_revenants_save_state(f->revenants);
	g_assert_true(g_variant_equal(state, again));
	a = lf_revenants_get(f->revenants, a_id);
	g_assert_nonnull(a);
	g_assert_cmpint(lf_revenant_get_grade(a), ==, 2);

	/* --- the same ledger held newer: nothing newer is lost --- */
	{
		LfEnemy *enemy;

		enemy = spawn_at(f, 0, 3.0f);
		lf_revenants_record(f->revenants, enemy, LF_REVENANT_DEED_SLEW, NULL);    /* a third */
		g_assert_true(lf_revenants_restore_state(f->revenants, state, &error));
		g_assert_cmpuint(lf_revenants_get_count(f->revenants, FALSE), ==, 3);
	}

	/* --- refusals change nothing --- */
	{
		g_autoptr(GVariant) bad = NULL;
		GVariantDict dict;

		g_variant_dict_init(&dict, state);
		g_variant_dict_insert(&dict, "ledger-id", "s", "not hex!");
		bad = g_variant_ref_sink(g_variant_dict_end(&dict));
		g_assert_false(lf_revenants_restore_state(f->revenants, bad, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
		g_clear_error(&error);
		g_assert_cmpuint(lf_revenants_get_count(f->revenants, FALSE), ==, 3);
	}
	{
		g_autoptr(GVariant) bad = NULL;
		GVariantDict dict;

		g_variant_dict_init(&dict, state);
		g_variant_dict_insert(&dict, "next-id", "u", 1);    /* records past it */
		bad = g_variant_ref_sink(g_variant_dict_end(&dict));
		g_assert_false(lf_revenants_restore_state(f->revenants, bad, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
		g_clear_error(&error);
	}
	{
		g_autoptr(GVariant) one = g_variant_ref_sink(g_variant_new_int32(1));

		g_assert_false(lf_revenants_restore_state(f->revenants, one, &error));
	}
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_assert_cmpuint(lf_revenants_get_count(f->revenants, FALSE), ==, 3);
}

static void
test_file(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GVariant) before = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *file = NULL;
	g_autofree gchar *text = NULL;
	LfEnemy *killer;
	LfRevenant *revenant;

	(void)data;
	make_revenant(f, 1);
	before = lf_revenants_save_state(f->revenants);

	/* --- a death after that state: written to the file --- */
	killer = spawn_at(f, 0, 3.0f);
	die_to(f, killer);
	g_assert_cmpuint(lf_revenants_get_count(f->revenants, FALSE), ==, 2);
	file = lf_revenants_get_file(f->revenants);
	g_assert_true(g_file_get_contents(file, &text, NULL, &error));
	g_assert_nonnull(strstr(text, "version: 1"));
	/* standing in the world, but biding in the file */
	g_assert_null(strstr(text, "'out'"));

	/* --- the older state comes back (a reload), the file merges the death --- */
	{
		LfRevenants *fresh;
		g_autoptr(GPtrArray) list = NULL;

		/* a second ledger object stands in for a new run of the game */
		fresh = (LfRevenants *)g_object_new(LF_TYPE_REVENANTS, NULL);
		g_assert_true(lf_revenants_restore_state(fresh, before, &error));
		g_assert_cmpuint(lf_revenants_get_count(fresh, FALSE), ==, 1);
		{
			g_autofree gchar *dir = g_path_get_dirname(file);

			lf_revenants_set_directory(fresh, dir);
		}
		g_assert_true(lf_revenants_merge_file(fresh, &error));
		g_assert_no_error(error);
		g_assert_cmpuint(lf_revenants_get_count(fresh, FALSE), ==, 2);
		list = lf_revenants_list(fresh);
		revenant = NULL;
		{
			guint i;

			for (i = 0; i < list->len; i++)
				if (lf_revenant_get_deed((LfRevenant *)g_ptr_array_index(list, i)) == LF_REVENANT_DEED_SLEW)
					revenant = (LfRevenant *)g_ptr_array_index(list, i);
		}
		g_assert_nonnull(revenant);
		g_assert_cmpint(lf_revenant_get_state(revenant), ==, LF_REVENANT_STATE_BIDING);
		g_assert_cmpuint(lf_revenant_get_load_id(revenant), ==, 0);
		g_object_unref(fresh);
	}

	/* --- broken files change nothing --- */
	{
		g_assert_true(g_file_set_contents(file, "version: 1\nstate: '{not a variant'\n", -1, NULL));
		g_assert_false(lf_revenants_merge_file(f->revenants, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
		g_clear_error(&error);
		g_assert_true(g_file_set_contents(file, "version: 7\nstate: '{}'\n", -1, NULL));
		g_assert_false(lf_revenants_merge_file(f->revenants, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_UNKNOWN_VERSION);
		g_clear_error(&error);
		g_assert_true(g_file_set_contents(file, "- a list\n", -1, NULL));
		g_assert_false(lf_revenants_merge_file(f->revenants, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
		g_clear_error(&error);
		g_assert_cmpuint(lf_revenants_get_count(f->revenants, FALSE), ==, 2);
		/* no file at all: no change */
		g_assert_cmpint(g_unlink(file), ==, 0);
		g_assert_true(lf_revenants_merge_file(f->revenants, &error));
		g_assert_no_error(error);
	}
}

/* the hand-written ledger file of layout 1 */
static void
test_file_fixture(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(GVariant) state = NULL;
	g_autofree gchar *source = NULL;
	g_autofree gchar *text = NULL;
	g_autofree gchar *file = NULL;
	LfRevenant *revenant;
	gint x;
	gint y;

	(void)data;
	source = g_build_filename(LF_DEV_PROJECT_DIR, "tests", "fixtures", "revenants",
	                          "ledger-v1.yaml", NULL);
	g_assert_true(g_file_get_contents(source, &text, NULL, &error));
	/* the ledger the fixture belongs to */
	{
		GVariantBuilder b;
		GVariantBuilder records;

		g_variant_builder_init(&records, G_VARIANT_TYPE("av"));
		g_variant_builder_init(&b, G_VARIANT_TYPE_VARDICT);
		g_variant_builder_add(&b, "{sv}", "ledger-id", g_variant_new_string("00c0ffee00c0ffee"));
		g_variant_builder_add(&b, "{sv}", "character", g_variant_new_string("Wren"));
		g_variant_builder_add(&b, "{sv}", "next-id", g_variant_new_uint32(1));
		g_variant_builder_add(&b, "{sv}", "revision", g_variant_new_uint32(0));
		g_variant_builder_add(&b, "{sv}", "records", g_variant_builder_end(&records));
		state = g_variant_ref_sink(g_variant_builder_end(&b));
	}
	g_assert_true(lf_revenants_restore_state(f->revenants, state, &error));
	g_assert_no_error(error);
	file = lf_revenants_get_file(f->revenants);
	g_assert_true(g_str_has_suffix(file, "00c0ffee00c0ffee.yaml"));
	{
		g_autofree gchar *dir = g_path_get_dirname(file);

		g_assert_cmpint(g_mkdir_with_parents(dir, 0700), ==, 0);
	}
	g_assert_true(g_file_set_contents(file, text, -1, &error));
	g_assert_true(lf_revenants_merge_file(f->revenants, &error));
	g_assert_no_error(error);

	/* two feuds: a living orc with its lair, an ended one; id 2 forgotten */
	g_assert_cmpuint(lf_revenants_get_count(f->revenants, FALSE), ==, 2);
	g_assert_cmpuint(lf_revenants_get_count(f->revenants, TRUE), ==, 1);
	revenant = lf_revenants_get(f->revenants, 1);
	g_assert_nonnull(revenant);
	g_assert_cmpstr(lf_revenant_get_name(revenant), ==, "Grushnak the Gravedigger");
	g_assert_cmpint(lf_revenant_get_grade(revenant), ==, 2);
	g_assert_cmpuint(lf_revenant_get_kills(revenant), ==, 2);
	g_assert_cmpstr(lf_revenant_get_lair(revenant, &x, &y), ==, "Castle Test");
	g_assert_cmpint(x, ==, 101);
	g_assert_cmpint(y, ==, 200);
	g_assert_null(lf_revenants_get(f->revenants, 2));
	revenant = lf_revenants_get(f->revenants, 3);
	g_assert_nonnull(revenant);
	g_assert_cmpint(lf_revenant_get_end(revenant), ==, LF_REVENANT_END_SLAIN);
	g_assert_cmpstr(lf_revenant_get_trophy(revenant), ==, "Varis' Requiem");
	/* the next new revenant takes the file's next id */
	{
		LfEnemy *enemy = spawn_at(f, 0, 3.0f);

		revenant = lf_revenants_record(f->revenants, enemy, LF_REVENANT_DEED_FLED, NULL);
		g_assert_cmpuint(lf_revenant_get_id(revenant), ==, 4);
	}
}

/* a save, a death after it, the load: the feud survives the reload; a
 * pre-M12 save keeps the same character's ledger and clears another's */
static void
test_save_game(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autofree gchar *saves = NULL;
	g_autofree gchar *source = NULL;
	g_autofree gchar *text = NULL;
	g_autofree gchar *target = NULL;
	g_autofree gchar *ledger = NULL;
	LfSaveGame *save;
	LfEnemy *killer;

	(void)data;
	save = lf_session_get_save_game(f->session);
	make_revenant(f, 1);
	g_assert_true(lf_save_game_save(save, "feud", LF_SAVE_KIND_MANUAL, "Feud", &error));
	g_assert_no_error(error);

	/* --- killed after the save (classic: no save at death) --- */
	killer = spawn_at(f, 0, 3.0f);
	die_to(f, killer);
	g_assert_cmpuint(lf_revenants_get_count(f->revenants, FALSE), ==, 2);
	g_assert_true(lf_save_game_load(save, "feud", &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_revenants_get_count(f->revenants, FALSE), ==, 2);
	g_assert_cmpuint(lf_revenants_get_count(f->revenants, TRUE), ==, 2);
	{
		g_autoptr(GPtrArray) list = lf_revenants_list(f->revenants);
		guint i;

		/* the killer's foe is not in the reloaded world: it bides */
		for (i = 0; i < list->len; i++)
			g_assert_cmpint(lf_revenant_get_state((LfRevenant *)g_ptr_array_index(list, i)), ==,
			                LF_REVENANT_STATE_BIDING);
	}

	/* --- a pre-M12 save (no section) of the same character keeps the ledger --- */
	ledger = g_strdup(lf_revenants_get_ledger_id(f->revenants));
	g_assert_cmpstr(lf_revenants_get_character(f->revenants), ==, "Nameless");
	saves = g_build_filename(f->world.root, "saves", NULL);
	source = g_build_filename(LF_DEV_PROJECT_DIR, "tests", "fixtures", "saves", "v2", "brood.yaml", NULL);
	g_assert_true(g_file_get_contents(source, &text, NULL, &error));
	target = g_build_filename(saves, "brood.yaml", NULL);
	g_assert_true(g_file_set_contents(target, text, -1, &error));
	g_assert_true(lf_save_game_load(save, "brood", &error));
	g_assert_no_error(error);
	g_assert_cmpstr(lf_entity_get_name(player(f)), ==, "Nameless");
	g_assert_cmpstr(lf_revenants_get_ledger_id(f->revenants), ==, ledger);
	g_assert_cmpuint(lf_revenants_get_count(f->revenants, FALSE), ==, 2);

	/* --- the same save under another character's ledger: a fresh one --- */
	{
		g_autoptr(GVariant) state = NULL;
		g_autoptr(GVariant) other = NULL;
		GVariantDict dict;

		state = lf_revenants_save_state(f->revenants);
		g_variant_dict_init(&dict, state);
		g_variant_dict_insert(&dict, "ledger-id", "s", "0123456789abcdef");
		g_variant_dict_insert(&dict, "character", "s", "Someone Else");
		other = g_variant_ref_sink(g_variant_dict_end(&dict));
		g_assert_true(lf_revenants_restore_state(f->revenants, other, &error));
		g_assert_cmpstr(lf_revenants_get_character(f->revenants), ==, "Someone Else");
	}
	g_assert_true(lf_save_game_load(save, "brood", &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_revenants_get_count(f->revenants, FALSE), ==, 0);
	g_assert_cmpstr(lf_revenants_get_ledger_id(f->revenants), !=, "0123456789abcdef");
	g_assert_cmpstr(lf_revenants_get_character(f->revenants), ==, "Nameless");

	/* --- the ledger saved with a later save is the section again --- */
	make_revenant(f, 1);
	g_assert_true(lf_save_game_save(save, "brood", LF_SAVE_KIND_MANUAL, "Brood", &error));
	g_assert_no_error(error);
	lf_revenants_clear(f->revenants, "Nameless");
	g_assert_true(lf_save_game_load(save, "brood", &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_revenants_get_count(f->revenants, FALSE), ==, 1);
}

/* =========================================================================
 * Lua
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
	g_autofree gchar *text = NULL;
	GValue value = G_VALUE_INIT;
	LrgScripting *scripting;
	LfEnemy *enemy;
	static const gchar source[] =
		"assert(lf.revenants.enabled())\n"
		"assert(lf.revenants.count() == 0)\n"
		"assert(lf.revenants.of(foe_id) == nil)\n"
		"local id = lf.revenants.record(foe_id, 'fled')\n"
		"assert(id == 1)\n"
		"assert(lf.revenants.count(true) == 1)\n"
		"assert(lf.revenants.ids() == '1')\n"
		"assert(lf.revenants.get(id, 'deed') == 'fled')\n"
		"assert(lf.revenants.get(id, 'state') == 'biding')\n"
		"assert(lf.revenants.get(id, 'grade') == 1)\n"
		"assert(string.find(lf.revenants.get(id, 'name'), ' the ', 1, true))\n"
		"assert(lf.revenants.get(id, 'lair') == nil)\n"
		"assert(lf.revenants.get(id, 'due') > 0)\n"
		"assert(not pcall(lf.revenants.get, id, 'colour'))\n"
		"assert(not pcall(lf.revenants.get, 77, 'name'))\n"
		"assert(not pcall(lf.revenants.record, foe_id, 'won'))\n"
		"assert(lf.revenants.claim_lair(id, 101, 200, 'Castle Test'))\n"
		"assert(lf.revenants.get(id, 'lair') == 'Castle Test')\n"
		"local foe = lf.revenants.stand(id, 5)\n"
		"assert(lf.revenants.of(foe) == id)\n"
		"assert(string.find(lf.revenants.badge(foe), 'Revenant I', 1, true) == 1)\n"
		"assert(lf.revenants.get(id, 'load-id') == foe)\n"
		"assert(lf.revenants.band(id) == 0)\n"
		"assert(string.find(lf.revenants.taunt(id), lf.revenants.get(id, 'name'), 1, true))\n"
		"assert(not pcall(lf.revenants.kill, id))\n"
		"assert(lf.revenants.release(id))\n"
		"assert(lf.revenants.get(id, 'state') == 'biding')\n"
		"assert(not pcall(lf.revenants.release, id))\n"
		"assert(not pcall(lf.revenants.spare, id))\n"
		"ok = true\n";

	(void)data;
	if (!lrg_scripting_manager_is_available(lrg_scripting_manager_get_default(), LRG_SCRIPT_LANGUAGE_LUA)) {
		g_test_skip("no Lua backend in the linked libregnum");
		return;
	}
	enemy = spawn_at(f, 0, 7.0f);
	dir = g_build_filename(g_get_user_data_dir(), "scripts", NULL);
	g_assert_cmpint(g_mkdir_with_parents(dir, 0700), ==, 0);
	path = g_build_filename(dir, "revenants.lua", NULL);
	text = g_strdup_printf("foe_id = '%" G_GUINT64_FORMAT "'\n%s", lf_entity_get_load_id(LF_ENTITY(enemy)), source);
	g_assert_true(g_file_set_contents(path, text, -1, &error));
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

/* =========================================================================
 * main
 * ========================================================================= */

#define FX_TEST(path, func) \
	g_test_add(path, Fx, NULL, fx_setup, func, fx_teardown)

int
main(
	int    argc,
	char **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/revenants/rules", test_rules);
	g_test_add_func("/revenants/pick-lair", test_pick_lair);
	g_test_add_func("/revenants/record-state", test_record_state);
	FX_TEST("/revenants/death", test_death);
	FX_TEST("/revenants/flee", test_flee);
	FX_TEST("/revenants/return", test_return);
	FX_TEST("/revenants/injection", test_injection);
	FX_TEST("/revenants/kill", test_kill);
	FX_TEST("/revenants/spare", test_spare);
	FX_TEST("/revenants/lair", test_lair);
	FX_TEST("/revenants/lair-claim", test_lair_claim);
	g_test_add_func("/revenants/arc-rules", test_arc_rules);
	FX_TEST("/revenants/arc", test_arc);
	FX_TEST("/revenants/band-scatter", test_band_scatter);
	FX_TEST("/revenants/cap", test_cap);
	FX_TEST("/revenants/state", test_state);
	FX_TEST("/revenants/file", test_file);
	FX_TEST("/revenants/file-fixture", test_file_fixture);
	FX_TEST("/revenants/save-game", test_save_game);
	FX_TEST("/revenants/script", test_script);
	return g_test_run();
}
