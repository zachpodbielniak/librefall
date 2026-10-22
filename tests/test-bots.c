/*
 * test-bots.c - bot brains, actors, the party and the session's bots (U17.2)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A new game in the synthetic world (lf-test-session.h), outside on the
 * terrain: companions are recruited beside the player and their brains
 * are tested two ways.  "Brain" tests call lf_bot_step() and
 * lf_bot_think() without stepping the session, so the world stands still
 * and only the decision is measured (targets, destinations, noticing,
 * the random draws); "live" tests step the session so the companion
 * bodies walk, fight, heal and loot for real.
 */

#include <librefall.h>
#include <libregnum.h>

#include <math.h>
#include <string.h>

#include "fixtures/lf-test-m3.h"
#include "fixtures/lf-test-session.h"

#define STEP (1.0 / 60.0)

typedef struct {
	LfTsWorld   world;
	LfSession  *session;
	LfBots     *bots;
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
	g_object_set(f->world.config, "debug-seed", 7, "saves-dir", saves, "debug-god-mode", TRUE,
	             "saves-autosave", FALSE, "bots-companions", TRUE, "bots-enabled", TRUE,
	             "bots-max-companions", 8, NULL);
	f->session = lf_ts_world_new_session(&f->world);
	options = lf_new_game_options_new_from_config(f->world.config);
	g_assert_true(lf_new_game_start(f->session, options, &error));
	g_assert_no_error(error);
	f->bots = lf_bots_get_for_session(f->session);
	g_assert_nonnull(f->bots);
	g_assert_true(lf_bots_attach(f->session) == f->bots);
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

static void
run(
	Fx      *f,
	gdouble  seconds
){
	guint i;

	for (i = 0; i < (guint)(seconds / STEP); i++)
		lf_session_step(f->session, STEP);
}

/* out of the synthetic dungeon (it has no floor) onto the terrain */
static void
go_outside(Fx *f)
{
	g_autoptr(GError) error = NULL;
	LfArrivalPoint arrival;
	LfWorld *world;

	world = lf_session_get_world(f->session);
	g_assert_true(lf_world_exit_interior(world, &error));
	g_assert_no_error(error);
	if (lf_world_get_arrival(world, &arrival)) {
		lf_session_teleport_player(f->session, arrival.position);
		lf_session_set_player_look(f->session, arrival.yaw, 0.0f);
	}
	run(f, 2.0);
	g_assert_cmpint(lf_world_get_space(world), ==, LF_SPACE_EXTERIOR);
}

/* a point @distance metres from the player along @yaw degrees, on the ground */
static void
ground_point(
	Fx      *f,
	gfloat   distance,
	gfloat   yaw,
	gfloat  *out
){
	LfCollisionWorld *collision;
	gfloat feet[3];
	gfloat probe[3];
	gfloat height;

	lf_session_get_player_position(f->session, feet);
	out[0] = feet[0] + distance * sinf(yaw * (gfloat)G_PI / 180.0f);
	out[1] = feet[1];
	out[2] = feet[2] + distance * cosf(yaw * (gfloat)G_PI / 180.0f);
	collision = lf_world_get_collision(lf_session_get_world(f->session));
	memcpy(probe, out, sizeof(probe));
	probe[1] += 2.0f;
	if (collision != NULL && lf_collision_world_probe_ground(collision, probe, 6.0f, &height))
		out[1] = height;
}

static LfEnemy *
spawn_rat(
	Fx     *f,
	gfloat  distance,
	gfloat  yaw
){
	g_autoptr(GError) error = NULL;
	LfEnemy *rat;
	gfloat point[3];

	ground_point(f, distance, yaw, point);
	rat = lf_entity_manager_spawn_enemy(lf_session_get_entities(f->session), 0, point, &error);
	g_assert_no_error(error);
	g_assert_nonnull(rat);
	return rat;
}

static LfBot *
recruit(
	Fx                *f,
	LfBotRole          role,
	LfBotDifficulty    difficulty,
	LfBotPersonality   personality
){
	g_autoptr(GError) error = NULL;
	LfBot *bot;

	bot = lf_bots_recruit(f->bots, role, difficulty, personality, -1, NULL, &error);
	g_assert_no_error(error);
	g_assert_nonnull(bot);
	return bot;
}

static LfEntity *
body_of(LfBot *bot)
{
	return lf_actor_get_entity(lf_bot_get_actor(bot));
}

/* brain only: the bot's clock advances and it thinks, the world stands */
static void
think_for(
	LfBot   *bot,
	gdouble  seconds
){
	gdouble t;

	for (t = 0.0; t < seconds; t += LF_BOT_THINK_SECONDS) {
		lf_bot_step(bot, LF_BOT_THINK_SECONDS);
		lf_bot_think(bot);
	}
}

static void
place(
	LfEntity *entity,
	Fx       *f,
	gfloat    distance,
	gfloat    yaw
){
	gfloat point[3];

	ground_point(f, distance, yaw, point);
	lf_entity_set_position(entity, point);
}

/* --- options and refusals --- */

static void
test_options(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfBot *bot;

	(void)data;
	go_outside(f);

	/* --- off: nothing is recruited and nothing runs --- */
	g_object_set(f->world.config, "bots-companions", FALSE, "bots-enabled", FALSE, NULL);
	g_assert_null(lf_bots_recruit(f->bots, LF_BOT_ROLE_TANK, LF_BOT_DIFFICULTY_NORMAL,
	                              LF_BOT_PERSONALITY_NONE, -1, NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_null(lf_bots_attach_player(f->bots, LF_BOT_ROLE_DAMAGE, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	lf_bots_update(f->bots, STEP);
	g_assert_cmpuint(lf_bots_get_last_thinks(f->bots), ==, 0);

	/* --- on: a class body, the party full at its size, bad mobiles --- */
	g_object_set(f->world.config, "bots-companions", TRUE, "bots-max-companions", 2, NULL);
	g_assert_null(lf_bots_recruit(f->bots, LF_BOT_ROLE_TANK, LF_BOT_DIFFICULTY_NORMAL,
	                              LF_BOT_PERSONALITY_NONE, 12, NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	bot = recruit(f, LF_BOT_ROLE_TANK, LF_BOT_DIFFICULTY_NORMAL, LF_BOT_PERSONALITY_NONE);
	g_assert_cmpuint(lf_bot_get_id(bot), ==, 1);
	g_assert_cmpstr(lf_actor_get_name(lf_bot_get_actor(bot)), ==, "Aldric");
	g_assert_true(LF_IS_ENEMY(body_of(bot)));
	g_assert_cmpint(lf_enemy_get_mobile_id(LF_ENEMY(body_of(bot))), ==, lf_bots_role_get_mobile(LF_BOT_ROLE_TANK));
	g_assert_cmpint(lf_entity_get_team(body_of(bot)), ==, LF_MOBILE_TEAM_PLAYER_ALLY);
	g_assert_false(lf_enemy_is_hostile(LF_ENEMY(body_of(bot))));
	g_assert_false(lf_entity_get_saved(body_of(bot)));
	g_assert_true(lf_enemy_ai_is_commanded(lf_enemy_get_ai(LF_ENEMY(body_of(bot)))));
	g_assert_cmpuint(lf_item_collection_get_count(lf_entity_get_items(body_of(bot))), ==, 0);
	g_assert_cmpint(lf_entity_get_gold(body_of(bot)), ==, 0);
	g_assert_true(lf_bots_is_companion(f->bots, bot));
	g_assert_true(lf_bots_find_by_name(f->bots, "aldric") == bot);
	g_assert_true(lf_bot_party_has_entity(LF_BOT_PARTY(lf_bots_get_party(f->bots)), body_of(bot)));
	recruit(f, LF_BOT_ROLE_HEALER, LF_BOT_DIFFICULTY_NORMAL, LF_BOT_PERSONALITY_NONE);
	g_assert_null(lf_bots_recruit(f->bots, LF_BOT_ROLE_DAMAGE, LF_BOT_DIFFICULTY_NORMAL,
	                              LF_BOT_PERSONALITY_NONE, -1, NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_cmpuint(lf_bot_party_get_size(LF_BOT_PARTY(lf_bots_get_party(f->bots))), ==, 3);

	/* --- the player's own brain: once --- */
	g_object_set(f->world.config, "bots-enabled", TRUE, NULL);
	g_assert_nonnull(lf_bots_attach_player(f->bots, LF_BOT_ROLE_DAMAGE, &error));
	g_assert_no_error(error);
	g_assert_null(lf_bots_attach_player(f->bots, LF_BOT_ROLE_DAMAGE, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);

	/* --- dismissal: the body leaves the world --- */
	{
		LfEntity *body;
		guint64 id;

		body = body_of(bot);
		id = lf_entity_get_load_id(body);
		g_assert_true(lf_bots_remove(f->bots, lf_bot_get_id(bot)));
		g_assert_null(lf_entity_manager_find(lf_session_get_entities(f->session), id));
		g_assert_false(lf_bots_remove(f->bots, 99));
	}
	lf_bots_clear(f->bots);
	g_assert_cmpuint(lf_bots_get_count(f->bots), ==, 0);
}

/* --- following: the tank in front, the healer behind --- */

static void
test_follow(
	Fx            *f,
	gconstpointer  data
){
	LfBot *tank;
	LfBot *healer;
	gfloat feet[3];
	gfloat point[3];
	gfloat body[3];
	gfloat yaw;
	gfloat ahead;

	(void)data;
	go_outside(f);
	tank = recruit(f, LF_BOT_ROLE_TANK, LF_BOT_DIFFICULTY_NORMAL, LF_BOT_PERSONALITY_NONE);
	healer = recruit(f, LF_BOT_ROLE_HEALER, LF_BOT_DIFFICULTY_NORMAL, LF_BOT_PERSONALITY_NONE);

	/* --- brain: places relative to the player's facing --- */
	lf_session_get_player_position(f->session, feet);
	lf_session_get_player_look(f->session, &yaw, NULL);
	lf_entity_set_position(body_of(tank), feet);
	lf_entity_set_position(body_of(healer), feet);
	lf_session_set_player_look(f->session, yaw, 0.0f);
	think_for(tank, 0.2);
	think_for(healer, 0.2);
	g_assert_cmpint(lf_bot_get_behaviour(tank), ==, LF_BOT_BEHAVIOUR_FOLLOW);
	g_assert_true(lf_bot_get_destination(tank, point));
	ahead = (point[0] - feet[0]) * sinf(yaw * (gfloat)G_PI / 180.0f) +
	        (point[2] - feet[2]) * cosf(yaw * (gfloat)G_PI / 180.0f);
	g_assert_cmpfloat(ahead, >, 1.5f);
	g_assert_true(lf_bot_get_destination(healer, point));
	ahead = (point[0] - feet[0]) * sinf(yaw * (gfloat)G_PI / 180.0f) +
	        (point[2] - feet[2]) * cosf(yaw * (gfloat)G_PI / 180.0f);
	g_assert_cmpfloat(ahead, <, -2.5f);

	/* --- live: the player walks away, the companions keep up --- */
	ground_point(f, 9.0f, yaw + 90.0f, point);
	lf_session_teleport_player(f->session, point);
	run(f, 8.0);
	lf_session_get_player_position(f->session, feet);
	lf_entity_get_position(body_of(tank), body);
	g_test_message("tank %g m from the player", (gdouble)hypotf(body[0] - feet[0], body[2] - feet[2]));
	g_assert_cmpfloat(hypotf(body[0] - feet[0], body[2] - feet[2]), <, 4.5f);
	lf_entity_get_position(body_of(healer), body);
	g_assert_cmpfloat(hypotf(body[0] - feet[0], body[2] - feet[2]), <, 5.5f);

	/* --- hold: stays where it was told --- */
	lf_bot_set_command(tank, LF_BOT_COMMAND_HOLD);
	lf_entity_get_position(body_of(tank), body);
	ground_point(f, 9.0f, yaw - 90.0f, point);
	lf_session_teleport_player(f->session, point);
	run(f, 3.0);
	lf_entity_get_position(body_of(tank), point);
	g_assert_cmpfloat(hypotf(body[0] - point[0], body[2] - point[2]), <, 1.2f);
	g_assert_cmpint(lf_bot_get_command(tank), ==, LF_BOT_COMMAND_HOLD);
}

/* --- the tank taunts, the foe turns on it --- */

static void
test_tank(
	Fx            *f,
	gconstpointer  data
){
	LfBot *tank;
	LfEnemy *rat;
	LfEnemyAi *ai;

	(void)data;
	go_outside(f);
	tank = recruit(f, LF_BOT_ROLE_TANK, LF_BOT_DIFFICULTY_EXPERT, LF_BOT_PERSONALITY_NONE);
	rat = spawn_rat(f, 4.0f, 0.0f);
	ai = lf_enemy_get_ai(rat);
	lf_enemy_ai_set_target(ai, LF_ENTITY(lf_session_get_player(f->session)));
	g_assert_true(lf_enemy_ai_get_target(ai) == LF_ENTITY(lf_session_get_player(f->session)));

	/* brain: the foe that fights the player is peeled off */
	think_for(tank, 0.4);
	g_assert_cmpint(lf_bot_get_behaviour(tank), ==, LF_BOT_BEHAVIOUR_FIGHT);
	g_assert_true(lf_bot_get_target(tank) == LF_ENTITY(rat));
	g_assert_cmpuint(lf_bot_get_taunts(tank), ==, 1);
	g_assert_true(lf_enemy_ai_get_target(ai) == body_of(tank));
	g_assert_true(lf_actor_get_engaged(lf_bot_get_actor(tank)) == LF_ENTITY(rat));
	/* the taunt waits for its pause */
	lf_enemy_ai_set_target(ai, LF_ENTITY(lf_session_get_player(f->session)));
	think_for(tank, 0.5);
	g_assert_cmpuint(lf_bot_get_taunts(tank), ==, 1);
	think_for(tank, 3.0);
	g_assert_cmpuint(lf_bot_get_taunts(tank), ==, 2);
	g_assert_true(lf_enemy_ai_get_target(ai) == body_of(tank));

	/* live: the tank kills it */
	run(f, 40.0);
	g_assert_true(lf_entity_is_dead(LF_ENTITY(rat)));
	g_assert_cmpuint(lf_bot_get_kills(tank), >=, 1);
	g_assert_false(lf_actor_taunt(lf_bot_get_actor(tank), LF_ENTITY(rat)));
}

/* --- the healer heals below the threshold, with spell points --- */

static void
test_healer(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfBot *healer;
	LfEntity *player;
	LfEntity *body;
	gint before;
	gint cost;

	(void)data;
	go_outside(f);
	g_object_set(f->world.config, "debug-god-mode", FALSE, NULL);
	healer = recruit(f, LF_BOT_ROLE_HEALER, LF_BOT_DIFFICULTY_EXPERT, LF_BOT_PERSONALITY_NONE);
	body = body_of(healer);
	player = LF_ENTITY(lf_session_get_player(f->session));
	cost = lf_actor_get_heal_cost(lf_bot_get_actor(healer));
	g_test_message("heal cost %d, healer magicka %d / %d", cost, lf_entity_get_magicka(body),
	               lf_entity_get_max_magicka(body));
	g_assert_cmpint(cost, >=, 5);
	g_assert_cmpint(lf_entity_get_max_magicka(body), >=, cost);
	lf_entity_set_magicka(body, lf_entity_get_max_magicka(body));
	place(body, f, 2.0f, 180.0f);

	/* --- above the threshold: nobody is healed --- */
	lf_entity_set_health(player, (gint)(lf_entity_get_max_health(player) * 0.9));
	think_for(healer, 1.0);
	g_assert_cmpuint(lf_bot_get_heals(healer), ==, 0);

	/* --- below: the heal spell, paid in spell points --- */
	lf_entity_set_health(player, MAX(lf_entity_get_max_health(player) / 3, 1));
	before = lf_entity_get_health(player);
	think_for(healer, 0.05);
	g_assert_cmpuint(lf_bot_get_heals(healer), ==, 1);
	g_assert_cmpint(lf_bot_get_behaviour(healer), ==, LF_BOT_BEHAVIOUR_HEAL);
	g_assert_true(lf_bot_get_target(healer) == player);
	g_assert_cmpint(lf_entity_get_health(player), >, before);
	g_assert_cmpint(lf_entity_get_magicka(body), ==, lf_entity_get_max_magicka(body) - cost);

	/* --- the heal's refusals --- */
	lf_entity_set_magicka(body, 0);
	g_assert_cmpint(lf_actor_cast_heal(lf_bot_get_actor(healer), player, &error), ==, -1);
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	lf_entity_set_magicka(body, lf_entity_get_max_magicka(body));
	place(body, f, LF_ACTOR_HEAL_RANGE + 6.0f, 180.0f);
	g_assert_cmpint(lf_actor_cast_heal(lf_bot_get_actor(healer), player, &error), ==, -1);
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	/* out of reach: the brain walks closer instead */
	lf_entity_set_health(player, MAX(lf_entity_get_max_health(player) / 3, 1));
	think_for(healer, 2.0);
	g_assert_cmpint(lf_bot_get_behaviour(healer), ==, LF_BOT_BEHAVIOUR_HEAL);
	g_assert_true(lf_bot_get_destination(healer, NULL));
	/* without spell points the healer cannot help */
	place(body, f, 2.0f, 180.0f);
	lf_entity_set_magicka(body, 0);
	before = (gint)lf_bot_get_heals(healer);
	think_for(healer, 2.0);
	g_assert_cmpint((gint)lf_bot_get_heals(healer), ==, before);
	g_assert_cmpint(lf_bot_get_behaviour(healer), !=, LF_BOT_BEHAVIOUR_HEAL);
}

/* --- damage: the party's focus, else the weakest --- */

static void
test_damage_focus(
	Fx            *f,
	gconstpointer  data
){
	LfBot *damage;
	LfEnemy *a;
	LfEnemy *b;

	(void)data;
	go_outside(f);
	damage = recruit(f, LF_BOT_ROLE_DAMAGE, LF_BOT_DIFFICULTY_EXPERT, LF_BOT_PERSONALITY_NONE);
	place(body_of(damage), f, 1.0f, 180.0f);
	a = spawn_rat(f, 5.0f, 40.0f);
	b = spawn_rat(f, 5.0f, -40.0f);
	lf_entity_set_health(LF_ENTITY(a), 3);
	lf_entity_set_health(LF_ENTITY(b), MAX(lf_entity_get_max_health(LF_ENTITY(b)), 4));

	think_for(damage, 0.3);
	g_assert_cmpint(lf_bot_get_behaviour(damage), ==, LF_BOT_BEHAVIOUR_FIGHT);
	g_assert_true(lf_bot_get_target(damage) == LF_ENTITY(a));

	/* the leader's target wins once the current one is due again */
	lf_bot_local_party_set_focus(lf_bots_get_party(f->bots), LF_ENTITY(b));
	g_assert_true(lf_bot_party_get_focus(LF_BOT_PARTY(lf_bots_get_party(f->bots))) == LF_ENTITY(b));
	think_for(damage, 1.2);
	g_assert_true(lf_bot_get_target(damage) == LF_ENTITY(b));

	/* no friendly fire: the player's blow does nothing to a companion */
	{
		gint before;

		before = lf_entity_get_health(body_of(damage));
		lf_entity_damage(body_of(damage), 5, LF_DAMAGE_SOURCE_MELEE, LF_ENTITY(lf_session_get_player(f->session)));
		g_assert_cmpint(lf_entity_get_health(body_of(damage)), ==, before);
		lf_entity_damage(body_of(damage), 1, LF_DAMAGE_SOURCE_MELEE, LF_ENTITY(b));
		g_assert_cmpint(lf_entity_get_health(body_of(damage)), ==, before - 1);
		lf_entity_set_health(body_of(damage), before);
	}

	/* the focus follows the foe the player hits */
	lf_bot_local_party_set_focus(lf_bots_get_party(f->bots), NULL);
	lf_entity_damage(LF_ENTITY(a), 1, LF_DAMAGE_SOURCE_MELEE, LF_ENTITY(lf_session_get_player(f->session)));
	lf_bots_update(f->bots, STEP);
	g_assert_true(lf_bot_party_get_focus(LF_BOT_PARTY(lf_bots_get_party(f->bots))) == LF_ENTITY(a));
}

/* --- difficulty: reaction time, aim error, decision quality --- */

/* seconds of thinking until @bot noticed @foe */
static gdouble
time_to_notice(
	LfBot    *bot,
	LfEntity *foe
){
	gdouble start;

	start = lf_bot_get_time(bot);
	lf_bot_think(bot);
	while (!lf_bot_has_noticed(bot, foe) && lf_bot_get_time(bot) - start < 5.0) {
		lf_bot_step(bot, STEP);
		if (lf_bot_wants_think(bot))
			lf_bot_think(bot);
	}
	return lf_bot_get_time(bot) - start;
}

static void
test_difficulty(
	Fx            *f,
	gconstpointer  data
){
	LfBotSkill skill;
	LfBot *easy;
	LfBot *expert;
	LfEnemy *rat;
	LfEnemy *others[3];
	gdouble slow;
	gdouble quick;
	guint off_easy;
	guint off_expert;
	guint i;

	(void)data;
	go_outside(f);
	easy = recruit(f, LF_BOT_ROLE_DAMAGE, LF_BOT_DIFFICULTY_EASY, LF_BOT_PERSONALITY_NONE);
	expert = recruit(f, LF_BOT_ROLE_DAMAGE, LF_BOT_DIFFICULTY_EXPERT, LF_BOT_PERSONALITY_NONE);
	lf_bot_get_skill(easy, &skill);
	g_assert_cmpfloat(skill.reaction, >, 0.8);
	lf_bot_get_skill(expert, &skill);
	g_assert_cmpfloat(skill.reaction, <, 0.2);

	/* --- reaction: the same foe, noticed late and early --- */
	rat = spawn_rat(f, 6.0f, 0.0f);
	slow = time_to_notice(easy, LF_ENTITY(rat));
	quick = time_to_notice(expert, LF_ENTITY(rat));
	g_test_message("noticed after %g s (easy) and %g s (expert)", slow, quick);
	g_assert_cmpfloat(slow, >=, 0.85);
	g_assert_cmpfloat(quick, <=, 0.15);
	g_assert_cmpfloat(slow, >, quick * 4.0);

	/* --- aim: the companion body's blows go wide by the difficulty --- */
	think_for(easy, 0.2);
	think_for(expert, 0.2);
	g_assert_cmpfloat(lf_enemy_ai_get_aim_error(lf_enemy_get_ai(LF_ENEMY(body_of(easy)))), ==, 25.0f);
	g_assert_cmpfloat(lf_enemy_ai_get_aim_error(lf_enemy_get_ai(LF_ENEMY(body_of(expert)))), ==, 1.0f);

	/* --- decisions: with a focus among four foes, the easy bot strays --- */
	for (i = 0; i < 3; i++)
		others[i] = spawn_rat(f, 6.0f, 60.0f + 60.0f * (gfloat)i);
	lf_bot_local_party_set_focus(lf_bots_get_party(f->bots), LF_ENTITY(rat));
	off_easy = 0;
	off_expert = 0;
	for (i = 0; i < 60; i++) {
		think_for(easy, 1.1);
		think_for(expert, 1.1);
		if (lf_bot_get_target(easy) != LF_ENTITY(rat))
			off_easy++;
		if (lf_bot_get_target(expert) != LF_ENTITY(rat))
			off_expert++;
	}
	g_test_message("off the focus: %u (easy), %u (expert) of 60", off_easy, off_expert);
	g_assert_cmpuint(off_expert, ==, 0);
	g_assert_cmpuint(off_easy, >=, 10);
	(void)others;

	/* --- a custom skill is clamped --- */
	skill.reaction = 99.0;
	skill.aim_error = -4.0f;
	skill.decision = 7.0;
	lf_bot_set_skill(easy, &skill);
	lf_bot_get_skill(easy, &skill);
	g_assert_cmpfloat(skill.reaction, ==, 5.0);
	g_assert_cmpfloat(skill.aim_error, ==, 0.0f);
	g_assert_cmpfloat(skill.decision, ==, 1.0);
}

/* --- personality: engage radius, thresholds, chat, the chat hook --- */

typedef struct {
	guint  lines;
	guint  messages;
	gchar *last;
} Chat;

static gboolean
on_bot_chat(
	LfHookEvent *event,
	gpointer     user_data
){
	Chat *chat;

	chat = (Chat *)user_data;
	chat->lines++;
	g_free(chat->last);
	chat->last = g_strdup(lf_hook_event_get_string(event, "reason"));
	return TRUE;
}

static void
on_message(
	LfSession   *session,
	const gchar *text,
	gpointer     user_data
){
	(void)session;
	(void)text;
	((Chat *)user_data)->messages++;
}

static void
test_personality(
	Fx            *f,
	gconstpointer  data
){
	Chat chat;
	LfBot *plain;
	LfBot *bold;
	LfBot *careful;
	LfBot *talker;
	LfEnemy *rat;
	guint id;
	gulong handler;

	(void)data;
	go_outside(f);
	plain = recruit(f, LF_BOT_ROLE_DAMAGE, LF_BOT_DIFFICULTY_EXPERT, LF_BOT_PERSONALITY_NONE);
	bold = recruit(f, LF_BOT_ROLE_DAMAGE, LF_BOT_DIFFICULTY_EXPERT, LF_BOT_PERSONALITY_AGGRESSIVE);
	careful = recruit(f, LF_BOT_ROLE_DAMAGE, LF_BOT_DIFFICULTY_EXPERT, LF_BOT_PERSONALITY_CAUTIOUS);
	talker = recruit(f, LF_BOT_ROLE_DAMAGE, LF_BOT_DIFFICULTY_EXPERT, LF_BOT_PERSONALITY_CHATTY);

	/* --- thresholds --- */
	g_assert_cmpfloat(lf_bot_get_flee_threshold(careful), >, lf_bot_get_flee_threshold(plain));
	g_assert_cmpfloat(lf_bot_get_flee_threshold(plain), >, lf_bot_get_flee_threshold(bold));
	g_assert_cmpfloat(lf_bot_get_heal_threshold(careful), >, lf_bot_get_heal_threshold(bold));
	lf_bot_set_personality(plain, LF_BOT_PERSONALITY_AGGRESSIVE | LF_BOT_PERSONALITY_CAUTIOUS);
	g_assert_cmpfloat(lf_bot_get_flee_threshold(plain), ==, 0.25);
	lf_bot_set_personality(plain, LF_BOT_PERSONALITY_NONE);

	/* --- a foe 16 m from the player: only the aggressive one goes --- */
	place(body_of(plain), f, 1.0f, 180.0f);
	place(body_of(bold), f, 1.0f, 180.0f);
	place(body_of(careful), f, 1.0f, 180.0f);
	rat = spawn_rat(f, 16.0f, 0.0f);
	think_for(plain, 0.3);
	think_for(bold, 0.3);
	think_for(careful, 0.3);
	g_assert_cmpint(lf_bot_get_behaviour(bold), ==, LF_BOT_BEHAVIOUR_FIGHT);
	g_assert_cmpint(lf_bot_get_behaviour(plain), !=, LF_BOT_BEHAVIOUR_FIGHT);
	g_assert_cmpint(lf_bot_get_behaviour(careful), !=, LF_BOT_BEHAVIOUR_FIGHT);
	/* at 10 m the plain one goes, the cautious one still not */
	place(LF_ENTITY(rat), f, 10.0f, 0.0f);
	think_for(plain, 0.3);
	think_for(careful, 0.3);
	g_assert_cmpint(lf_bot_get_behaviour(plain), ==, LF_BOT_BEHAVIOUR_FIGHT);
	g_assert_cmpint(lf_bot_get_behaviour(careful), !=, LF_BOT_BEHAVIOUR_FIGHT);

	/* --- chat: the chatty one speaks, the plain one does not --- */
	memset(&chat, 0, sizeof(chat));
	handler = g_signal_connect(f->session, "message", G_CALLBACK(on_message), &chat);
	place(body_of(talker), f, 1.0f, 180.0f);
	think_for(talker, 0.3);
	g_assert_cmpuint(lf_bot_get_lines(plain), ==, 1);    /* the forced greeting */
	g_assert_cmpuint(lf_bot_get_lines(talker), >=, 2);   /* greeting, engage */
	g_assert_cmpuint(chat.messages, >=, 1);
	/* a mod that consumes the hook speaks instead */
	id = lf_hook_bus_connect_full(lf_session_get_hooks(f->session), LF_HOOK_BOT_CHAT, "test", on_bot_chat,
	                              &chat, NULL, 0);
	chat.messages = 0;
	g_assert_true(lf_bot_chat(talker, LF_BOT_CHAT_REASON_COMMAND, TRUE));
	g_assert_cmpuint(chat.lines, ==, 1);
	g_assert_cmpstr(chat.last, ==, "command");
	g_assert_cmpuint(chat.messages, ==, 0);
	/* not forced, within the pause of the engage line: nothing */
	g_assert_false(lf_bot_chat(talker, LF_BOT_CHAT_REASON_KILL, FALSE));
	g_assert_false(lf_bot_chat(plain, LF_BOT_CHAT_REASON_KILL, FALSE));
	lf_hook_bus_disconnect(lf_session_get_hooks(f->session), id);
	g_signal_handler_disconnect(f->session, handler);
	g_free(chat.last);
}

/* --- commands: follow, assist, attack, rest --- */

static void
test_commands(
	Fx            *f,
	gconstpointer  data
){
	LfBot *bot;
	LfEnemy *rat;
	LfEntity *body;

	(void)data;
	go_outside(f);
	bot = recruit(f, LF_BOT_ROLE_DAMAGE, LF_BOT_DIFFICULTY_EXPERT, LF_BOT_PERSONALITY_NONE);
	body = body_of(bot);
	place(body, f, 1.0f, 180.0f);
	rat = spawn_rat(f, 8.0f, 0.0f);

	/* assist: a foe that fights nobody of the party is left alone ... */
	lf_bot_set_command(bot, LF_BOT_COMMAND_ASSIST);
	think_for(bot, 0.3);
	g_assert_cmpint(lf_bot_get_behaviour(bot), !=, LF_BOT_BEHAVIOUR_FIGHT);
	/* ... until the leader fights it */
	lf_bot_local_party_set_focus(lf_bots_get_party(f->bots), LF_ENTITY(rat));
	think_for(bot, 0.3);
	g_assert_cmpint(lf_bot_get_behaviour(bot), ==, LF_BOT_BEHAVIOUR_FIGHT);
	lf_bot_local_party_set_focus(lf_bots_get_party(f->bots), NULL);

	/* follow: within 12 m of the leader it is fought */
	lf_bot_set_command(bot, LF_BOT_COMMAND_FOLLOW);
	think_for(bot, 0.3);
	g_assert_cmpint(lf_bot_get_behaviour(bot), ==, LF_BOT_BEHAVIOUR_FIGHT);

	/* attack: farther too */
	place(LF_ENTITY(rat), f, 18.0f, 0.0f);
	think_for(bot, 1.2);
	g_assert_cmpint(lf_bot_get_behaviour(bot), !=, LF_BOT_BEHAVIOUR_FIGHT);
	lf_bot_set_command(bot, LF_BOT_COMMAND_ATTACK);
	think_for(bot, 0.3);
	g_assert_cmpint(lf_bot_get_behaviour(bot), ==, LF_BOT_BEHAVIOUR_FIGHT);

	/* rest: nothing near, the companion body recovers */
	lf_entity_die(LF_ENTITY(rat), NULL);
	lf_bot_set_command(bot, LF_BOT_COMMAND_REST);
	lf_entity_set_health(body, MAX(lf_entity_get_max_health(body) / 4, 1));
	think_for(bot, 0.3);
	g_assert_cmpint(lf_bot_get_behaviour(bot), ==, LF_BOT_BEHAVIOUR_REST);
	{
		gint before;

		before = lf_entity_get_health(body);
		think_for(bot, 5.0);
		g_assert_cmpint(lf_entity_get_health(body), >, before);
	}

	/* every bot at once */
	g_assert_cmpuint(lf_bots_command_all(f->bots, LF_BOT_COMMAND_FOLLOW), ==, 1);
	g_assert_cmpint(lf_bot_get_command(bot), ==, LF_BOT_COMMAND_FOLLOW);
}

/* --- loot rules --- */

static LfContainer *
pile_at(
	Fx       *f,
	LfEntity *near,
	guint64   load_id,
	gint      gold
){
	LfContainer *pile;
	LfItemTemplateTable *templates;
	LfItem *coins;
	gfloat feet[3];

	lf_entity_get_position(near, feet);
	pile = lf_container_new(LF_CONTAINER_KIND_RANDOM_TREASURE, load_id, feet);
	templates = lf_session_get_item_templates(f->session);
	coins = lf_item_new_gold(templates, gold);
	lf_item_collection_add(lf_container_get_items(pile), coins);
	g_object_unref(coins);
	lf_loot_system_add(lf_session_get_loot(f->session), pile);
	return pile;
}

static void
test_loot(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(LfContainer) pile = NULL;
	LfBot *bot;
	LfEntity *player;
	gint gold;

	(void)data;
	go_outside(f);
	bot = recruit(f, LF_BOT_ROLE_DAMAGE, LF_BOT_DIFFICULTY_EXPERT, LF_BOT_PERSONALITY_NONE);
	place(body_of(bot), f, 2.0f, 180.0f);
	player = LF_ENTITY(lf_session_get_player(f->session));
	pile = pile_at(f, body_of(bot), G_GUINT64_CONSTANT(4242), 120);

	/* none: the pile stays */
	lf_bot_set_loot_rule(bot, LF_BOT_LOOT_RULE_NONE);
	think_for(bot, 0.3);
	g_assert_cmpint(lf_bot_get_behaviour(bot), !=, LF_BOT_BEHAVIOUR_LOOT);
	g_assert_cmpuint(lf_item_collection_get_count(lf_container_get_items(pile)), ==, 1);

	/* gold: taken, and it is the player's */
	gold = lf_entity_get_gold(player);
	lf_bot_set_loot_rule(bot, LF_BOT_LOOT_RULE_GOLD);
	think_for(bot, 0.3);
	g_assert_cmpuint(lf_bot_get_looted(bot), ==, 1);
	g_assert_cmpuint(lf_item_collection_get_count(lf_container_get_items(pile)), ==, 0);
	g_assert_cmpint(lf_entity_get_gold(player), >=, gold + 120);

	/* a pile beyond the leash from the leader is left */
	{
		g_autoptr(LfContainer) far = NULL;

		place(body_of(bot), f, 18.0f, 180.0f);
		far = pile_at(f, body_of(bot), G_GUINT64_CONSTANT(4243), 30);
		think_for(bot, 0.3);
		g_assert_cmpuint(lf_item_collection_get_count(lf_container_get_items(far)), ==, 1);
		/* the loot-greedy one fetches from twice as far: still leashed */
		g_assert_cmpint(lf_bot_get_behaviour(bot), !=, LF_BOT_BEHAVIOUR_LOOT);
	}

	/* a walk to a pile out of reach */
	{
		g_autoptr(LfContainer) near = NULL;
		gfloat at[3];

		place(body_of(bot), f, 1.0f, 180.0f);
		ground_point(f, 6.0f, 90.0f, at);
		near = lf_container_new(LF_CONTAINER_KIND_RANDOM_TREASURE, G_GUINT64_CONSTANT(4244), at);
		{
			LfItem *coins;

			coins = lf_item_new_gold(lf_session_get_item_templates(f->session), 10);
			lf_item_collection_add(lf_container_get_items(near), coins);
			g_object_unref(coins);
		}
		lf_loot_system_add(lf_session_get_loot(f->session), near);
		think_for(bot, 0.3);
		g_assert_cmpint(lf_bot_get_behaviour(bot), ==, LF_BOT_BEHAVIOUR_LOOT);
		g_assert_true(lf_bot_get_destination(bot, at));
		/* live: it walks there and empties it */
		run(f, 8.0);
		g_assert_cmpuint(lf_item_collection_get_count(lf_container_get_items(near)), ==, 0);
	}
}

/* --- flee below the threshold; a potion first --- */

static gint
heal_recipe(LfEffectRegistry *registry)
{
	g_autoptr(GArray) keys = NULL;
	guint i;

	keys = lf_effect_registry_get_recipe_keys(registry);
	for (i = 0; keys != NULL && i < keys->len; i++) {
		LfEffect *effect;
		gint key;

		key = g_array_index(keys, gint, i);
		effect = lf_effect_registry_get_recipe_effect(registry, key);
		if (effect != NULL && g_strcmp0(lf_effect_get_key(effect), LF_EFFECT_KEY_HEAL_HEALTH) == 0)
			return key;
	}
	return 0;
}

static void
test_flee(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfEffectRegistry *registry;
	LfBot *bot;
	LfEntity *body;
	LfEnemy *rat;
	LfItem *potion;
	gfloat feet[3];
	gfloat rat_feet[3];
	gfloat point[3];
	gint recipe;

	(void)data;
	go_outside(f);
	bot = recruit(f, LF_BOT_ROLE_DAMAGE, LF_BOT_DIFFICULTY_EXPERT, LF_BOT_PERSONALITY_NONE);
	body = body_of(bot);
	place(body, f, 1.0f, 180.0f);
	rat = spawn_rat(f, 3.0f, 180.0f);

	/* hurt but above the threshold: it fights */
	lf_entity_set_health(body, (gint)(lf_entity_get_max_health(body) * 0.5) + 1);
	think_for(bot, 0.3);
	g_assert_cmpint(lf_bot_get_behaviour(bot), ==, LF_BOT_BEHAVIOUR_FIGHT);

	/* below: away from the foe */
	lf_entity_set_health(body, MAX(lf_entity_get_max_health(body) / 10, 1));
	think_for(bot, 0.2);
	g_assert_cmpint(lf_bot_get_behaviour(bot), ==, LF_BOT_BEHAVIOUR_FLEE);
	g_assert_null(lf_bot_get_target(bot));
	g_assert_true(lf_bot_get_destination(bot, point));
	lf_entity_get_position(body, feet);
	lf_entity_get_position(LF_ENTITY(rat), rat_feet);
	g_assert_cmpfloat(hypotf(point[0] - rat_feet[0], point[2] - rat_feet[2]), >,
	                  hypotf(feet[0] - rat_feet[0], feet[2] - rat_feet[2]));

	/* with a healing potion it drinks first */
	registry = lf_effect_manager_get_registry(lf_entity_get_effects(body));
	g_assert_nonnull(registry);
	recipe = heal_recipe(registry);
	if (recipe == 0) {
		g_test_message("no healing recipe registered: the potion part is skipped");
		return;
	}
	potion = lf_potion_create_item(registry, lf_session_get_item_templates(f->session), recipe, 1, &error);
	g_assert_no_error(error);
	lf_item_collection_add(lf_entity_get_items(body), potion);
	g_object_unref(potion);
	g_assert_nonnull(lf_actor_find_healing_potion(lf_bot_get_actor(bot)));
	lf_bot_set_command(bot, LF_BOT_COMMAND_FOLLOW);
	think_for(bot, 0.2);
	g_assert_cmpuint(lf_bot_get_heals(bot), ==, 1);
	g_assert_null(lf_actor_find_healing_potion(lf_bot_get_actor(bot)));
}

/* --- determinism under one seed --- */

static void
record_run(
	Fx      *f,
	GString *trace
){
	LfBot *tank;
	LfBot *damage;
	guint i;

	go_outside(f);
	tank = recruit(f, LF_BOT_ROLE_TANK, LF_BOT_DIFFICULTY_EASY, LF_BOT_PERSONALITY_CHATTY);
	damage = recruit(f, LF_BOT_ROLE_DAMAGE, LF_BOT_DIFFICULTY_EASY, LF_BOT_PERSONALITY_NONE);
	spawn_rat(f, 5.0f, 30.0f);
	spawn_rat(f, 6.0f, -30.0f);
	spawn_rat(f, 7.0f, 0.0f);
	for (i = 0; i < 600; i++) {
		lf_session_step(f->session, STEP);
		if (i % 30 == 0) {
			gfloat a[3];
			gfloat b[3];

			lf_entity_get_position(body_of(tank), a);
			lf_entity_get_position(body_of(damage), b);
			g_string_append_printf(trace, "%u %d %d %.4f %.4f %.4f %.4f %u %u|", i,
			                       (gint)lf_bot_get_behaviour(tank), (gint)lf_bot_get_behaviour(damage),
			                       (gdouble)a[0], (gdouble)a[2], (gdouble)b[0], (gdouble)b[2],
			                       lf_bot_get_kills(tank) + lf_bot_get_kills(damage), lf_bot_get_lines(tank));
		}
	}
}

static void
test_determinism(void)
{
	g_autoptr(GString) first = NULL;
	g_autoptr(GString) second = NULL;
	Fx f;

	first = g_string_new(NULL);
	second = g_string_new(NULL);
	fx_setup(&f, NULL);
	record_run(&f, first);
	fx_teardown(&f, NULL);
	fx_setup(&f, NULL);
	record_run(&f, second);
	fx_teardown(&f, NULL);
	g_assert_cmpstr(first->str, ==, second->str);
}

/* --- twenty bots inside the budget --- */

static void
test_budget(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	gint64 total;
	guint max_thinks;
	guint i;

	(void)data;
	go_outside(f);
	g_object_set(f->world.config, "bots-thinks-per-frame", 8, NULL);
	for (i = 0; i < 20; i++) {
		g_autoptr(LfBodyActor) actor = NULL;
		LfEnemy *body;
		gfloat point[3];

		ground_point(f, 3.0f + (gfloat)(i % 5), (gfloat)i * 18.0f, point);
		body = lf_entity_manager_spawn_enemy(lf_session_get_entities(f->session), 128 + (gint)(i % 18), point,
		                                     &error);
		g_assert_no_error(error);
		actor = lf_body_actor_new(f->session, body, NULL);
		g_assert_nonnull(lf_bots_add(f->bots, LF_ACTOR(actor), (LfBotRole)(i % 3), &error));
		g_assert_no_error(error);
	}
	for (i = 0; i < 6; i++)
		spawn_rat(f, 12.0f, (gfloat)i * 60.0f);
	g_assert_cmpuint(lf_bots_get_count(f->bots), ==, 20);

	total = 0;
	max_thinks = 0;
	for (i = 0; i < 240; i++) {
		lf_session_step(f->session, STEP);
		total += lf_bots_get_last_update_us(f->bots);
		max_thinks = MAX(max_thinks, lf_bots_get_last_thinks(f->bots));
	}
	g_test_message("20 bots: %.1f us a frame on average, at most %u thinks", (gdouble)total / 240.0,
	               max_thinks);
	g_assert_cmpuint(max_thinks, <=, 8);
	g_assert_cmpuint(max_thinks, >=, 1);
	/* well inside a 60 Hz frame (2 ms on average) */
	g_assert_cmpfloat((gdouble)total / 240.0, <, 2000.0);
	/* every bot got its thinks over the 4 seconds */
	for (i = 0; i < lf_bots_get_count(f->bots); i++)
		g_assert_cmpuint(lf_bot_get_thinks(lf_bots_get_bot(f->bots, i)), >=, 20);
}

/* --- saved companions, a new body in a new space --- */

static void
test_save_and_spaces(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GVariant) bad = NULL;
	LfSaveGame *save;
	LfBot *tank;
	LfEntity *body;
	LfEntity *later;
	guint64 old_id;
	gint health;

	(void)data;

	/* --- in the dungeon, then outside: the companion comes along --- */
	g_assert_cmpint(lf_world_get_space(lf_session_get_world(f->session)), ==, LF_SPACE_DUNGEON);
	tank = recruit(f, LF_BOT_ROLE_TANK, LF_BOT_DIFFICULTY_HARD, LF_BOT_PERSONALITY_CHATTY);
	body = body_of(tank);
	old_id = lf_entity_get_load_id(body);
	health = MAX(lf_entity_get_max_health(body) - 3, 1);
	lf_entity_set_health(body, health);
	lf_session_step(f->session, STEP);
	go_outside(f);
	later = body_of(tank);
	g_assert_true(later != body);
	g_assert_true(lf_entity_manager_find(lf_session_get_entities(f->session), lf_entity_get_load_id(later)) == later);
	g_assert_null(lf_entity_manager_find(lf_session_get_entities(f->session), old_id));
	g_assert_cmpint(lf_entity_get_team(later), ==, LF_MOBILE_TEAM_PLAYER_ALLY);
	g_assert_cmpstr(lf_entity_get_name(later), ==, "Aldric");
	g_test_message("health %d -> %d", health, lf_entity_get_health(later));
	g_assert_cmpint(lf_entity_get_health(later), <=, lf_entity_get_max_health(later));

	/* --- the section's state round trip --- */
	lf_bot_set_command(tank, LF_BOT_COMMAND_ASSIST);
	lf_bot_set_loot_rule(tank, LF_BOT_LOOT_RULE_ALL);
	state = lf_bots_save_state(f->bots);
	lf_bots_clear(f->bots);
	g_assert_cmpuint(lf_bots_get_count(f->bots), ==, 0);
	g_assert_true(lf_bots_restore_state(f->bots, state, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_bots_get_count(f->bots), ==, 0);    /* bodies on the next frame */
	lf_session_step(f->session, STEP);
	g_assert_cmpuint(lf_bots_get_count(f->bots), ==, 1);
	tank = lf_bots_get_bot(f->bots, 0);
	g_assert_cmpuint(lf_bot_get_id(tank), ==, 1);
	g_assert_cmpint(lf_bot_get_role(tank), ==, LF_BOT_ROLE_TANK);
	g_assert_cmpint(lf_bot_get_difficulty(tank), ==, LF_BOT_DIFFICULTY_HARD);
	g_assert_cmpint(lf_bot_get_personality(tank), ==, LF_BOT_PERSONALITY_CHATTY);
	g_assert_cmpint(lf_bot_get_command(tank), ==, LF_BOT_COMMAND_ASSIST);
	g_assert_cmpint(lf_bot_get_loot_rule(tank), ==, LF_BOT_LOOT_RULE_ALL);
	g_assert_cmpstr(lf_actor_get_name(lf_bot_get_actor(tank)), ==, "Aldric");

	/* --- refusals: no dictionary; a broken record is left behind --- */
	bad = g_variant_ref_sink(g_variant_new_string("nope"));
	g_assert_false(lf_bots_restore_state(f->bots, bad, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_cmpuint(lf_bots_get_count(f->bots), ==, 1);
	{
		g_autoptr(GVariant) broken = NULL;

		broken = g_variant_ref_sink(g_variant_new_parsed(
			"{'next-id': <uint32 5>, 'companions': <[<{'id': <uint32 2>, 'name': <'Bryn'>, 'mobile': <3>,"
			" 'role': <'tank'>}>, <{'id': <uint32 3>, 'name': <'Corwen'>, 'mobile': <132>, 'role': <'healer'>,"
			" 'health': <-1>, 'magicka': <-1>}>]>}"));
		g_assert_true(lf_bots_restore_state(f->bots, broken, &error));
		g_assert_no_error(error);
		lf_session_step(f->session, STEP);
		g_assert_cmpuint(lf_bots_get_count(f->bots), ==, 1);
		g_assert_cmpint(lf_bot_get_role(lf_bots_get_bot(f->bots, 0)), ==, LF_BOT_ROLE_HEALER);
		/* the next recruit's id goes past the saved ones */
		g_assert_cmpuint(lf_bot_get_id(recruit(f, LF_BOT_ROLE_DAMAGE, LF_BOT_DIFFICULTY_NORMAL,
		                                       LF_BOT_PERSONALITY_NONE)), ==, 5);
	}

	/* --- a real save and load --- */
	save = lf_session_get_save_game(f->session);
	g_assert_cmpuint(lf_save_game_get_section_version(save, LF_BOTS_SAVE_SECTION), ==, 1);
	g_assert_true(lf_save_game_save(save, "bots", LF_SAVE_KIND_MANUAL, NULL, &error));
	g_assert_no_error(error);
	lf_bots_clear(f->bots);
	g_assert_true(lf_save_game_load(save, "bots", &error));
	g_assert_no_error(error);
	run(f, 0.1);
	g_assert_cmpuint(lf_bots_get_count(f->bots), ==, 2);
	g_assert_nonnull(lf_bots_find_by_name(f->bots, "Corwen"));
	/* the companion bodies were never written into the space records */
	{
		g_autoptr(GVariant) records = NULL;
		g_autofree gchar *text = NULL;

		records = lf_entity_manager_save_state(lf_session_get_entities(f->session));
		text = g_variant_print(records, FALSE);
		g_assert_null(strstr(text, "Corwen"));
	}

	/* --- a new game has no companions --- */
	{
		g_autoptr(LfNewGameOptions) options = NULL;

		options = lf_new_game_options_new_from_config(f->world.config);
		g_assert_true(lf_new_game_start(f->session, options, &error));
		g_assert_no_error(error);
		g_assert_cmpuint(lf_bots_get_count(f->bots), ==, 0);
	}
}

/* --- the player's own character, driven by the same brain --- */

static void
test_player_bot(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfBot *bot;
	LfEnemy *rat;

	(void)data;
	go_outside(f);
	bot = lf_bots_attach_player(f->bots, LF_BOT_ROLE_DAMAGE, &error);
	g_assert_no_error(error);
	g_assert_true(LF_IS_PLAYER_ACTOR(lf_bot_get_actor(bot)));
	g_assert_true(body_of(bot) == LF_ENTITY(lf_session_get_player(f->session)));
	g_assert_false(lf_actor_closes_in(lf_bot_get_actor(bot)));
	lf_bot_set_difficulty(bot, LF_BOT_DIFFICULTY_EXPERT);
	rat = spawn_rat(f, 4.0f, 0.0f);
	/* a level-1 character misses a rat often and the enhanced AI's rat
	 * backs off at low health, so how long the kill takes depends on the
	 * dice: wait for it, within a generous bound, rather than a fixed time */
	{
		guint k;

		for (k = 0; k < 30 && !lf_entity_is_dead(LF_ENTITY(rat)); k++)
			run(f, 10.0);
	}
	g_assert_cmpuint(lf_player_actor_get_swings(LF_PLAYER_ACTOR(lf_bot_get_actor(bot))), >, 0);
	g_assert_true(lf_entity_is_dead(LF_ENTITY(rat)));
	g_assert_cmpuint(lf_bot_get_kills(bot), >=, 1);
}

/* --- G2: gear, heals from the spellbook, the player at range --- */

/* a piece better than what it wears: the companion puts it on, the player gets nothing */
static void
test_gear(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfContainer) pile = NULL;
	LfItemTemplateTable *templates;
	LfEquipTable *equipment;
	LfItem *helm;
	LfItem *rags;
	LfBot *bot;
	LfEntity *body;
	guint player_items;
	gfloat feet[3];

	(void)data;
	go_outside(f);
	bot = recruit(f, LF_BOT_ROLE_DAMAGE, LF_BOT_DIFFICULTY_EXPERT, LF_BOT_PERSONALITY_NONE);
	body = body_of(bot);
	templates = lf_session_get_item_templates(f->session);
	/* a daedric helm (DFU Armor 5, ArmorMaterialTypes.Daedric 0x0208) */
	helm = lf_item_new_armor(templates, 5, 0x0208, &error);
	g_assert_no_error(error);
	g_assert_nonnull(helm);
	lf_entity_get_position(body, feet);
	pile = lf_container_new(LF_CONTAINER_KIND_RANDOM_TREASURE, G_GUINT64_CONSTANT(5150), feet);
	lf_item_collection_add(lf_container_get_items(pile), helm);
	player_items = lf_item_collection_get_count(lf_entity_get_items(LF_ENTITY(lf_session_get_player(f->session))));
	g_assert_true(lf_actor_take(lf_bot_get_actor(bot), pile, helm));
	equipment = lf_entity_get_equipment(body);
	g_assert_true(lf_equip_table_get_item(equipment, lf_item_get_equip_slot(helm)) == helm);
	g_assert_cmpuint(lf_body_actor_get_upgrades(LF_BODY_ACTOR(lf_bot_get_actor(bot))), ==, 1);
	g_assert_cmpint(lf_entity_get_armor_value(body, LF_BODY_PART_HEAD), <, 100);
	g_assert_cmpuint(lf_item_collection_get_count(lf_entity_get_items(LF_ENTITY(lf_session_get_player(f->session)))),
	                 ==, player_items);
	g_object_unref(helm);

	/* a worse one (leather) goes to the player as before */
	rags = lf_item_new_armor(templates, 5, 0, &error);
	g_assert_no_error(error);
	lf_item_collection_add(lf_container_get_items(pile), rags);
	g_assert_true(lf_actor_take(lf_bot_get_actor(bot), pile, rags));
	g_assert_cmpuint(lf_body_actor_get_upgrades(LF_BODY_ACTOR(lf_bot_get_actor(bot))), ==, 1);
	g_assert_cmpuint(lf_item_collection_get_count(lf_entity_get_items(LF_ENTITY(lf_session_get_player(f->session)))),
	                 ==, player_items + 1);
	g_object_unref(rags);
}

/* a healer with a stronger heal of its own casts that one */
static void
test_heal_spellbook(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfEffectBundleSettings) spell = NULL;
	LfEffectSettings effect;
	LfEntity *player;
	LfEntity *body;
	LfBot *healer;
	gint mend;
	gint healed;

	(void)data;
	go_outside(f);
	g_object_set(f->world.config, "debug-god-mode", FALSE, NULL);
	healer = recruit(f, LF_BOT_ROLE_HEALER, LF_BOT_DIFFICULTY_EXPERT, LF_BOT_PERSONALITY_NONE);
	body = body_of(healer);
	player = LF_ENTITY(lf_session_get_player(f->session));
	mend = lf_actor_get_heal_cost(lf_bot_get_actor(healer));
	spell = lf_effect_bundle_settings_new(LF_BUNDLE_TYPE_SPELL, LF_EFFECT_TARGET_TOUCH, LF_EFFECT_ELEMENT_MAGIC);
	lf_effect_bundle_settings_set_name(spell, "Great Mending");
	lf_effect_settings_init_default(&effect);
	effect.magnitude_base_min = 40;
	effect.magnitude_base_max = 40;
	lf_effect_bundle_settings_add_effect(spell, LF_EFFECT_KEY_HEAL_HEALTH, &effect);
	lf_spellbook_add_spell(lf_entity_get_spellbook(body), spell);
	g_assert_cmpint(lf_actor_get_heal_cost(lf_bot_get_actor(healer)), >, mend);
	lf_entity_set_max_magicka(body, 500);
	lf_entity_set_magicka(body, 500);
	place(body, f, 2.0f, 180.0f);
	lf_entity_set_health(player, 1);
	healed = lf_actor_cast_heal(lf_bot_get_actor(healer), player, &error);
	g_assert_no_error(error);
	g_assert_cmpint(healed, >=, MIN(40, lf_entity_get_max_health(player) - 1));
}

/* the driven player shoots a bow and casts at a foe beyond the swing */
static void
test_player_at_range(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfEffectBundleSettings) bolt = NULL;
	LfEffectSettings effect;
	LfPlayerActor *actor;
	LfEntity *player;
	LfBot *bot;
	LfEnemy *rat;

	(void)data;
	go_outside(f);
	bot = lf_bots_attach_player(f->bots, LF_BOT_ROLE_DAMAGE, &error);
	g_assert_no_error(error);
	actor = LF_PLAYER_ACTOR(lf_bot_get_actor(bot));
	player = LF_ENTITY(lf_session_get_player(f->session));
	g_assert_cmpfloat(lf_player_actor_get_range(actor), ==, 0.0f);

	/* --- a spell at range: the brain keeps its distance and casts --- */
	bolt = lf_effect_bundle_settings_new(LF_BUNDLE_TYPE_SPELL, LF_EFFECT_TARGET_SINGLE_AT_RANGE,
	                                     LF_EFFECT_ELEMENT_FIRE);
	lf_effect_bundle_settings_set_name(bolt, "Spark");
	lf_effect_settings_init_default(&effect);
	effect.magnitude_base_min = 30;
	effect.magnitude_base_max = 30;
	lf_effect_bundle_settings_add_effect(bolt, "Damage-Health", &effect);
	lf_spellbook_add_spell(lf_entity_get_spellbook(player), bolt);
	lf_entity_set_max_magicka(player, 1000);
	lf_entity_set_magicka(player, 1000);
	g_assert_cmpfloat(lf_player_actor_get_range(actor), >, 0.0f);
	rat = spawn_rat(f, 9.0f, 0.0f);
	lf_bot_set_difficulty(bot, LF_BOT_DIFFICULTY_EXPERT);
	run(f, 20.0);
	g_assert_cmpuint(lf_player_actor_get_casts(actor), >, 0);
	(void)rat;
}

/* --- the script functions and the slash command --- */

static gboolean
lua_available(void)
{
	return lrg_scripting_manager_is_available(lrg_scripting_manager_get_default(), LRG_SCRIPT_LANGUAGE_LUA);
}

static void
test_script_and_slash(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(LfModHost) host = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *owner = NULL;
	LrgScripting *scripting;
	LfMacroRunner *runner;
	GValue value = G_VALUE_INIT;

	(void)data;
	go_outside(f);

	/* --- /companion --- */
	runner = lf_macro_runner_get_for_session(f->session);
	g_assert_nonnull(runner);
	g_assert_true(lf_macro_runner_has_command(runner, "companion"));
	g_assert_true(lf_macro_runner_run_text(runner, "test", "/companion recruit healer expert chatty", NULL, &error) > 0);
	g_assert_no_error(error);
	run(f, 0.1);
	g_assert_cmpuint(lf_bots_get_count(f->bots), ==, 1);
	g_assert_cmpint(lf_bot_get_role(lf_bots_get_bot(f->bots, 0)), ==, LF_BOT_ROLE_HEALER);
	g_assert_cmpint(lf_bot_get_difficulty(lf_bots_get_bot(f->bots, 0)), ==, LF_BOT_DIFFICULTY_EXPERT);
	g_assert_cmpint(lf_bot_get_personality(lf_bots_get_bot(f->bots, 0)), ==, LF_BOT_PERSONALITY_CHATTY);
	g_assert_true(lf_macro_runner_run_text(runner, "test", "/companion hold", NULL, &error) > 0);
	run(f, 0.1);
	g_assert_cmpint(lf_bot_get_command(lf_bots_get_bot(f->bots, 0)), ==, LF_BOT_COMMAND_HOLD);
	g_assert_true(lf_macro_runner_run_text(runner, "test", "/companion dismiss all", NULL, &error) > 0);
	run(f, 0.1);
	g_assert_cmpuint(lf_bots_get_count(f->bots), ==, 0);

	/* --- lf.bots.* --- */
	if (!lua_available()) {
		g_test_skip("the lua scripting backend is not built into libregnum");
		return;
	}
	host = lf_mod_host_new(f->world.config, f->world.hooks, NULL);
	lf_mod_host_set_session(host, f->session);
	path = g_build_filename(f->world.root, "bots.lua", NULL);
	g_assert_true(g_file_set_contents(path,
		"id = lf.bots.spawn('tank', 'expert', 'chatty,aggressive', 'Brannoc')\n"
		"role = lf.bots.role(id)\n"
		"healer = lf.bots.role(id, 'healer')\n"
		"diff = lf.bots.difficulty(id)\n"
		"pers = lf.bots.personality(id)\n"
		"name = lf.bots.name(id)\n"
		"rule = lf.bots.loot_rule(id, 'gold')\n"
		"ok = lf.bots.command(id, 'hold')\n"
		"all = lf.bots.command(0, 'follow')\n"
		"list_ok = lf.bots.list() == tostring(id) and id == 2\n"
		"n = lf.bots.count()\n"
		"has_body = lf.bots.entity(id) ~= nil\n"
		"said = lf.bots.say(id, 'greeting')\n"
		"bad = pcall(lf.bots.spawn, 'wizard')\n"
		"none = pcall(lf.bots.role, 99)\n"
		"gone = lf.bots.remove(id)\n", -1, &error));
	owner = lf_mod_host_load_script_file(host, path, &error);
	g_assert_no_error(error);
	g_assert_nonnull(owner);
	scripting = LRG_SCRIPTING(lf_mod_host_get_scripting(host, owner));
#define EXPECT_STRING(name, expected) G_STMT_START { \
		g_assert_true(lrg_scripting_get_global(scripting, name, &value, &error)); \
		g_assert_cmpstr(g_value_get_string(&value), ==, expected); \
		g_value_unset(&value); \
	} G_STMT_END
#define EXPECT_TRUE(name, expected) G_STMT_START { \
		g_assert_true(lrg_scripting_get_global(scripting, name, &value, &error)); \
		g_assert_cmpint(g_value_get_boolean(&value), ==, expected); \
		g_value_unset(&value); \
	} G_STMT_END
	EXPECT_STRING("role", "tank");
	EXPECT_STRING("healer", "healer");
	EXPECT_STRING("diff", "expert");
	EXPECT_STRING("pers", "aggressive,chatty");
	EXPECT_STRING("name", "Brannoc");
	EXPECT_STRING("rule", "gold");
	EXPECT_TRUE("list_ok", TRUE);
	EXPECT_TRUE("ok", TRUE);
	EXPECT_TRUE("all", TRUE);
	EXPECT_TRUE("has_body", TRUE);
	EXPECT_TRUE("said", TRUE);
	EXPECT_TRUE("bad", FALSE);
	EXPECT_TRUE("none", FALSE);
	EXPECT_TRUE("gone", TRUE);
#undef EXPECT_STRING
#undef EXPECT_TRUE
	g_assert_cmpuint(lf_bots_get_count(f->bots), ==, 0);
}

/* --- the party and actor interfaces on their own --- */

static void
test_party(void)
{
	g_autoptr(LfBotLocalParty) party = NULL;

	party = lf_bot_local_party_new(NULL);
	g_assert_null(lf_bot_party_get_leader(LF_BOT_PARTY(party)));
	g_assert_cmpuint(lf_bot_party_get_size(LF_BOT_PARTY(party)), ==, 0);
	g_assert_null(lf_bot_party_get_member(LF_BOT_PARTY(party), 0));
	g_assert_null(lf_bot_party_get_focus(LF_BOT_PARTY(party)));
	g_assert_false(lf_bot_party_has_entity(LF_BOT_PARTY(party), NULL));
	g_assert_false(lf_bot_local_party_remove(party, NULL));
	g_assert_cmpint(lf_bot_role_get_type() != G_TYPE_INVALID, ==, TRUE);
	g_assert_cmpstr(lf_enum_to_nick(LF_TYPE_BOT_BEHAVIOUR, LF_BOT_BEHAVIOUR_FLEE), ==, "flee");
	g_assert_cmpstr(lf_enum_to_nick(LF_TYPE_BOT_COMMAND, LF_BOT_COMMAND_RETURN), ==, "return");
	g_assert_cmpstr(lf_enum_to_nick(LF_TYPE_HOOK_POINT, LF_HOOK_BOT_CHAT), ==, "bot-chat");
	g_assert_cmpint(lf_hook_point_get_reduction(LF_HOOK_BOT_CHAT), ==, LF_HOOK_REDUCTION_CONSUMABLE);
}

int
main(
	int    argc,
	char **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/bots/party", test_party);
	g_test_add("/bots/options", Fx, NULL, fx_setup, test_options, fx_teardown);
	g_test_add("/bots/follow", Fx, NULL, fx_setup, test_follow, fx_teardown);
	g_test_add("/bots/tank", Fx, NULL, fx_setup, test_tank, fx_teardown);
	g_test_add("/bots/healer", Fx, NULL, fx_setup, test_healer, fx_teardown);
	g_test_add("/bots/damage-focus", Fx, NULL, fx_setup, test_damage_focus, fx_teardown);
	g_test_add("/bots/difficulty", Fx, NULL, fx_setup, test_difficulty, fx_teardown);
	g_test_add("/bots/personality", Fx, NULL, fx_setup, test_personality, fx_teardown);
	g_test_add("/bots/commands", Fx, NULL, fx_setup, test_commands, fx_teardown);
	g_test_add("/bots/loot", Fx, NULL, fx_setup, test_loot, fx_teardown);
	g_test_add("/bots/flee", Fx, NULL, fx_setup, test_flee, fx_teardown);
	g_test_add_func("/bots/determinism", test_determinism);
	g_test_add("/bots/budget", Fx, NULL, fx_setup, test_budget, fx_teardown);
	g_test_add("/bots/save-and-spaces", Fx, NULL, fx_setup, test_save_and_spaces, fx_teardown);
	g_test_add("/bots/player-bot", Fx, NULL, fx_setup, test_player_bot, fx_teardown);
	g_test_add("/bots/gear", Fx, NULL, fx_setup, test_gear, fx_teardown);
	g_test_add("/bots/heal-spellbook", Fx, NULL, fx_setup, test_heal_spellbook, fx_teardown);
	g_test_add("/bots/player-at-range", Fx, NULL, fx_setup, test_player_at_range, fx_teardown);
	g_test_add("/bots/script-and-slash", Fx, NULL, fx_setup, test_script_and_slash, fx_teardown);
	return g_test_run();
}
