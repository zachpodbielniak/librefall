/*
 * test-combat.c - melee, weapon view, recoil and death (M3, U3.5)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hermetic: sessions run over the synthetic ARENA2 of lf-test-session
 * (G_TEST_OPTION_ISOLATE_DIRS).  Entities are bare LfEnemy instances
 * placed with the contract's real setters, so target selection, the
 * swing state machine, death handling and the script functions are
 * checked independently of the rules (U3.2) and entity behaviour
 * (U3.3); the checks that need those units' damage and attack rolls
 * assert them (the units are integrated).
 */

#include <librefall.h>
#include <libregnum.h>

#include <math.h>
#include <string.h>

#include "combat/lf-combat-private.h"
#include "fixtures/lf-test-data.h"
#include "fixtures/lf-test-session.h"

/* ------------------------------------------------------------------ */
/* helpers                                                              */

typedef struct {
	guint     swings;
	gint      last_direction;
	guint     hits;
	guint     misses;
	LfEntity *last_target;   /* not owned */
	gint      last_damage;
} MeleeLog;

static void
on_swing(
	LfMelee          *melee,
	LfSwingDirection  direction,
	gpointer          user_data
){
	MeleeLog *log;

	(void)melee;
	log = (MeleeLog *)user_data;
	log->swings++;
	log->last_direction = (gint)direction;
}

static void
on_hit(
	LfMelee  *melee,
	LfEntity *target,
	gint      damage,
	gpointer  user_data
){
	MeleeLog *log;

	(void)melee;
	log = (MeleeLog *)user_data;
	log->hits++;
	log->last_target = target;
	log->last_damage = damage;
}

static void
on_miss(
	LfMelee  *melee,
	LfEntity *target,
	gpointer  user_data
){
	MeleeLog *log;

	(void)melee;
	log = (MeleeLog *)user_data;
	log->misses++;
	log->last_target = target;
}

static void
watch_melee(
	LfMelee  *melee,
	MeleeLog *log
){
	memset(log, 0, sizeof(*log));
	log->last_direction = -1;
	g_signal_connect(melee, "swing", G_CALLBACK(on_swing), log);
	g_signal_connect(melee, "hit", G_CALLBACK(on_hit), log);
	g_signal_connect(melee, "miss", G_CALLBACK(on_miss), log);
}

typedef struct {
	GArray *clips;     /* gint */
	gfloat  x;
	gfloat  y;
	gfloat  z;
	gboolean positional;
} SoundLog;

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
	SoundLog *log;

	(void)session;
	(void)volume;
	log = (SoundLog *)user_data;
	g_array_append_val(log->clips, clip);
	log->positional = positional;
	log->x = (gfloat)x;
	log->y = (gfloat)y;
	log->z = (gfloat)z;
}

static gboolean
heard(
	SoundLog *log,
	gint      clip
){
	guint i;

	for (i = 0; i < log->clips->len; i++) {
		if (g_array_index(log->clips, gint, i) == clip)
			return TRUE;
	}
	return FALSE;
}

/* the rules give real attack timing (U3.2 merged) */
static gboolean
rules_available(void)
{
	return lf_formulas_melee_weapon_anim_time(50, LF_WEAPON_TYPE_MELEE, FALSE) > 0.0f;
}

/* entities take damage (U3.3 merged) */
static gboolean
damage_available(void)
{
	g_autoptr(LfEnemy) probe = NULL;

	probe = (LfEnemy *)g_object_new(LF_TYPE_ENEMY, NULL);
	lf_entity_set_max_health(LF_ENTITY(probe), 10);
	lf_entity_set_health(LF_ENTITY(probe), 10);
	lf_entity_damage(LF_ENTITY(probe), 3, LF_DAMAGE_SOURCE_SCRIPT, NULL);
	return lf_entity_get_health(LF_ENTITY(probe)) == 7;
}

/* a hostile enemy with feet at (x, y, z) */
static LfEnemy *
make_enemy(
	gfloat x,
	gfloat y,
	gfloat z
){
	LfEnemy *enemy;
	gfloat feet[3];

	enemy = (LfEnemy *)g_object_new(LF_TYPE_ENEMY, NULL);
	feet[0] = x;
	feet[1] = y;
	feet[2] = z;
	lf_entity_set_position(LF_ENTITY(enemy), feet);
	lf_entity_set_name(LF_ENTITY(enemy), "Test Rat");
	lf_entity_set_load_id(LF_ENTITY(enemy), G_GUINT64_CONSTANT(4242));
	lf_entity_set_max_health(LF_ENTITY(enemy), 30);
	lf_entity_set_health(LF_ENTITY(enemy), 30);
	return enemy;
}

/* steps the melee by whole frames of its current swing */
static void
run_frames(
	LfMelee *melee,
	gfloat   tick,
	guint    frames
){
	guint i;

	for (i = 0; i < frames; i++)
		lf_melee_update(melee, tick * 1.0001f);
}

static void
set_swing_mode(
	LfConfig          *config,
	LfWeaponSwingMode  mode
){
	g_object_set(config, "controls-weapon-swing-mode", mode, NULL);
}

/* ------------------------------------------------------------------ */
/* pure pieces                                                          */

static void
test_gesture_sectors(void)
{
	/* DFU's sections: 30 degree cones about right, left and down */
	g_assert_cmpint(lf_melee_gesture_direction(1.0f, 0.0f), ==, LF_SWING_DIRECTION_RIGHT);
	g_assert_cmpint(lf_melee_gesture_direction(1.0f, 0.2f), ==, LF_SWING_DIRECTION_RIGHT);
	g_assert_cmpint(lf_melee_gesture_direction(1.0f, -0.2f), ==, LF_SWING_DIRECTION_RIGHT);
	g_assert_cmpint(lf_melee_gesture_direction(0.0f, 1.0f), ==, LF_SWING_DIRECTION_UP);
	g_assert_cmpint(lf_melee_gesture_direction(1.0f, 1.0f), ==, LF_SWING_DIRECTION_UP);
	g_assert_cmpint(lf_melee_gesture_direction(-1.0f, 1.0f), ==, LF_SWING_DIRECTION_UP);
	g_assert_cmpint(lf_melee_gesture_direction(-1.0f, 0.1f), ==, LF_SWING_DIRECTION_LEFT);
	g_assert_cmpint(lf_melee_gesture_direction(-1.0f, -0.1f), ==, LF_SWING_DIRECTION_LEFT);
	g_assert_cmpint(lf_melee_gesture_direction(-1.0f, -1.0f), ==, LF_SWING_DIRECTION_DOWN_LEFT);
	g_assert_cmpint(lf_melee_gesture_direction(0.0f, -1.0f), ==, LF_SWING_DIRECTION_DOWN);
	g_assert_cmpint(lf_melee_gesture_direction(0.1f, -1.0f), ==, LF_SWING_DIRECTION_DOWN);
	g_assert_cmpint(lf_melee_gesture_direction(1.0f, -1.0f), ==, LF_SWING_DIRECTION_DOWN_RIGHT);

	/* every swing direction has its strike, "none" none */
	g_assert_cmpint(lf_melee_state_for_direction(LF_SWING_DIRECTION_DOWN), ==,
	                LF_WEAPON_STATE_STRIKE_DOWN);
	g_assert_cmpint(lf_melee_state_for_direction(LF_SWING_DIRECTION_DOWN_LEFT), ==,
	                LF_WEAPON_STATE_STRIKE_DOWN_LEFT);
	g_assert_cmpint(lf_melee_state_for_direction(LF_SWING_DIRECTION_LEFT), ==,
	                LF_WEAPON_STATE_STRIKE_LEFT);
	g_assert_cmpint(lf_melee_state_for_direction(LF_SWING_DIRECTION_RIGHT), ==,
	                LF_WEAPON_STATE_STRIKE_RIGHT);
	g_assert_cmpint(lf_melee_state_for_direction(LF_SWING_DIRECTION_DOWN_RIGHT), ==,
	                LF_WEAPON_STATE_STRIKE_DOWN_RIGHT);
	g_assert_cmpint(lf_melee_state_for_direction(LF_SWING_DIRECTION_UP), ==,
	                LF_WEAPON_STATE_STRIKE_UP);
	g_assert_cmpint(lf_melee_state_for_direction(LF_SWING_DIRECTION_UP_LEFT), ==,
	                LF_WEAPON_STATE_STRIKE_UP);
	g_assert_cmpint(lf_melee_state_for_direction(LF_SWING_DIRECTION_UP_RIGHT), ==,
	                LF_WEAPON_STATE_STRIKE_UP);
	g_assert_cmpint(lf_melee_state_for_direction(LF_SWING_DIRECTION_NONE), ==,
	                LF_WEAPON_STATE_IDLE);
}

static void
test_back_facing(void)
{
	gfloat target[3] = { 0.0f, 0.0f, 0.0f };
	gfloat behind[3] = { 0.0f, 0.0f, -2.0f };
	gfloat front[3] = { 0.0f, 0.0f, 2.0f };
	gfloat side[3] = { 2.0f, 0.0f, 0.0f };
	gfloat slightly[3] = { 0.5f, 0.0f, -2.0f };

	/* yaw 0 looks along +Z: an attacker at -Z sees its back */
	g_assert_true(lf_melee_is_back_facing(target, 0.0f, behind));
	g_assert_true(lf_melee_is_back_facing(target, 0.0f, slightly));
	g_assert_false(lf_melee_is_back_facing(target, 0.0f, front));
	g_assert_false(lf_melee_is_back_facing(target, 0.0f, side));
	g_assert_true(lf_melee_is_back_facing(target, 180.0f, front));
	g_assert_false(lf_melee_is_back_facing(target, 0.0f, target));
}

static void
test_timing_and_sounds(void)
{
	gfloat seconds;

	/* DFU GetMeleeWeaponAnimTime: 3 * (115 - Speed) / 980 */
	seconds = lf_melee_get_anim_time(50, LF_WEAPON_TYPE_MELEE, FALSE);
	g_assert_cmpfloat_with_epsilon(seconds, 3.0f * 65.0f / 980.0f, 1e-4f);
	seconds = lf_melee_get_anim_time(100, LF_WEAPON_TYPE_LONG_BLADE, FALSE);
	g_assert_cmpfloat_with_epsilon(seconds, 3.0f * 15.0f / 980.0f, 1e-4f);
	g_assert_cmpfloat(lf_melee_get_anim_time(-50, LF_WEAPON_TYPE_MELEE, FALSE), >, 0.0f);
	g_assert_cmpfloat(lf_melee_get_anim_time(500, LF_WEAPON_TYPE_MELEE, FALSE), >, 0.0f);

	/* swing and equip sounds by template (dagger 113 .. long bow 130) */
	g_assert_cmpint(lf_melee_swing_sound(113), ==, LF_COMBAT_CLIP_SWING_HIGH_PITCH);
	g_assert_cmpint(lf_melee_swing_sound(120), ==, LF_COMBAT_CLIP_SWING_MEDIUM_PITCH);
	g_assert_cmpint(lf_melee_swing_sound(122), ==, LF_COMBAT_CLIP_SWING_LOW_PITCH);
	g_assert_cmpint(lf_melee_swing_sound(130), ==, LF_COMBAT_CLIP_ARROW_SHOOT);
	g_assert_cmpint(lf_melee_swing_sound(-1), ==, LF_COMBAT_CLIP_SWING_HIGH_PITCH);
	g_assert_cmpint(lf_melee_equip_sound(127), ==, LF_COMBAT_CLIP_EQUIP_AXE);
	g_assert_cmpint(lf_melee_equip_sound(123), ==, LF_COMBAT_CLIP_EQUIP_TWO_HANDED);
	g_assert_cmpint(lf_melee_equip_sound(115), ==, LF_COMBAT_CLIP_EQUIP_STAFF);
	g_assert_cmpint(lf_melee_equip_sound(0), ==, LF_SOUND_CLIP_NONE);
}

/* ------------------------------------------------------------------ */
/* target selection                                                     */

static void
test_target_selection(void)
{
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(LfHookBus) hooks = NULL;
	g_autoptr(LfRandom) random = NULL;
	g_autoptr(LfEntityManager) manager = NULL;
	g_autoptr(LfPlayer) player = NULL;
	g_autoptr(LfEnemy) near = NULL;
	g_autoptr(LfEnemy) far = NULL;
	g_autoptr(LfEnemy) behind = NULL;
	g_autoptr(LfEnemy) passive = NULL;
	g_autoptr(LfEnemy) ally = NULL;
	gfloat eye[3] = { 0.0f, 1.7f, 0.0f };
	gfloat forward[3] = { 0.0f, 0.0f, 1.0f };
	gfloat right[3] = { 1.0f, 0.0f, 0.0f };
	gfloat point[3];
	gfloat distance;
	LfEntity *target;

	config = lf_config_new();
	hooks = lf_hook_bus_new();
	random = lf_random_new(7);
	manager = lf_entity_manager_new(config, hooks, NULL, NULL, random);
	player = lf_player_new("Me", NULL);
	lf_entity_manager_set_player(manager, player);

	/* nothing there */
	g_assert_null(lf_melee_find_target(manager, NULL, LF_ENTITY(player), eye, forward,
	                                   NULL, NULL));

	/* in reach in front: found, impact on its surface towards the eye */
	near = make_enemy(0.0f, 0.0f, 1.5f);
	lf_entity_manager_add(manager, LF_ENTITY(near));
	target = lf_melee_find_target(manager, NULL, LF_ENTITY(player), eye, forward,
	                              &distance, point);
	g_assert_true(target == LF_ENTITY(near));
	g_assert_cmpfloat_with_epsilon(point[2], 1.5f - LF_ENEMY_AI_RADIUS, 1e-3f);
	g_assert_cmpfloat_with_epsilon(point[1], 1.7f, 1e-3f);
	g_assert_cmpfloat_with_epsilon(distance, 1.5f - LF_ENEMY_AI_RADIUS, 1e-3f);

	/* looking 90 degrees away misses it */
	g_assert_null(lf_melee_find_target(manager, NULL, LF_ENTITY(player), eye, right,
	                                   NULL, NULL));

	/* out of reach, behind, passive and allied enemies are not struck */
	lf_entity_manager_remove(manager, LF_ENTITY(near));
	far = make_enemy(0.0f, 0.0f, LF_MELEE_REACH + LF_MELEE_SPHERE_RADIUS + LF_ENEMY_AI_RADIUS + 0.2f);
	behind = make_enemy(0.0f, 0.0f, -1.0f);
	/* beside the look line, inside the arc: the arc protects them */
	passive = make_enemy(0.6f, 0.0f, 1.0f);
	lf_enemy_set_hostile(passive, FALSE);
	ally = make_enemy(-0.6f, 0.0f, 1.0f);
	lf_entity_set_team(LF_ENTITY(ally), LF_MOBILE_TEAM_PLAYER_ALLY);
	lf_entity_manager_add(manager, LF_ENTITY(far));
	lf_entity_manager_add(manager, LF_ENTITY(behind));
	lf_entity_manager_add(manager, LF_ENTITY(passive));
	lf_entity_manager_add(manager, LF_ENTITY(ally));
	g_assert_null(lf_melee_find_target(manager, NULL, LF_ENTITY(player), eye, forward,
	                                   NULL, NULL));

	/* DFU: a passive enemy the look points straight at is struck */
	{
		gfloat ahead[3] = { 0.0f, 0.0f, 1.0f };
		gfloat aside[3] = { 0.6f, 0.0f, 1.0f };

		lf_entity_set_position(LF_ENTITY(passive), ahead);
		target = lf_melee_find_target(manager, NULL, LF_ENTITY(player), eye, forward,
		                              NULL, NULL);
		g_assert_true(target == LF_ENTITY(passive));
		lf_entity_set_position(LF_ENTITY(passive), aside);
	}

	/* far below the eye (a different floor) is out of reach too */
	lf_entity_manager_add(manager, LF_ENTITY(near));
	{
		gfloat low[3] = { 0.0f, -6.0f, 1.5f };

		lf_entity_set_position(LF_ENTITY(near), low);
		g_assert_null(lf_melee_find_target(manager, NULL, LF_ENTITY(player), eye, forward,
		                                   NULL, NULL));
		low[1] = 0.0f;
		lf_entity_set_position(LF_ENTITY(near), low);
	}

	/* the nearest of two candidates wins */
	{
		g_autoptr(LfEnemy) nearer = NULL;

		nearer = make_enemy(0.3f, 0.0f, 0.9f);
		lf_entity_manager_add(manager, LF_ENTITY(nearer));
		target = lf_melee_find_target(manager, NULL, LF_ENTITY(player), eye, forward,
		                              &distance, NULL);
		g_assert_true(target == LF_ENTITY(nearer));
		lf_entity_manager_remove(manager, LF_ENTITY(nearer));
	}

	/* the dead are not struck (needs lf_entity_die(), U3.3) */
	lf_entity_die(LF_ENTITY(near), NULL);
	if (lf_entity_is_dead(LF_ENTITY(near)))
		g_assert_null(lf_melee_find_target(manager, NULL, LF_ENTITY(player), eye, forward,
		                                   NULL, NULL));
}

/* a wall (the plane z = 0.8, x and y within +-5) between eye and target */
static LfCollisionWorld *
make_wall(void)
{
	g_autoptr(LfCollisionGeometry) geometry = NULL;
	g_autoptr(GError) error = NULL;
	LfCollisionWorld *world;
	gfloat a[3] = { -5.0f, -1.0f, 0.8f };
	gfloat b[3] = { 5.0f, -1.0f, 0.8f };
	gfloat c[3] = { 5.0f, 5.0f, 0.8f };
	gfloat d[3] = { -5.0f, 5.0f, 0.8f };

	geometry = lf_collision_geometry_new();
	lf_collision_geometry_append_triangle(geometry, a, b, c, LF_COLLISION_TAG_STATIC);
	lf_collision_geometry_append_triangle(geometry, a, c, d, LF_COLLISION_TAG_STATIC);
	world = lf_collision_world_new();
	g_assert_true(lf_collision_world_set_static(world, geometry, &error));
	g_assert_no_error(error);
	return world;
}

static void
test_target_behind_wall(void)
{
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(LfHookBus) hooks = NULL;
	g_autoptr(LfRandom) random = NULL;
	g_autoptr(LfEntityManager) manager = NULL;
	g_autoptr(LfPlayer) player = NULL;
	g_autoptr(LfEnemy) enemy = NULL;
	g_autoptr(LfCollisionWorld) wall = NULL;
	g_autoptr(LfCollisionWorld) empty = NULL;
	gfloat eye[3] = { 0.0f, 1.7f, 0.0f };
	gfloat forward[3] = { 0.0f, 0.0f, 1.0f };

	config = lf_config_new();
	hooks = lf_hook_bus_new();
	random = lf_random_new(7);
	manager = lf_entity_manager_new(config, hooks, NULL, NULL, random);
	player = lf_player_new("Me", NULL);
	enemy = make_enemy(0.0f, 0.0f, 1.8f);
	lf_entity_manager_add(manager, LF_ENTITY(enemy));

	/* no geometry: struck; a wall in between: not */
	empty = lf_collision_world_new();
	g_assert_true(lf_melee_find_target(manager, empty, LF_ENTITY(player), eye, forward,
	                                   NULL, NULL) == LF_ENTITY(enemy));
	wall = make_wall();
	g_assert_null(lf_melee_find_target(manager, wall, LF_ENTITY(player), eye, forward,
	                                   NULL, NULL));

	/* in front of the wall it is struck again */
	{
		gfloat feet[3] = { 0.0f, 0.0f, 0.6f };

		lf_entity_set_position(LF_ENTITY(enemy), feet);
		g_assert_true(lf_melee_find_target(manager, wall, LF_ENTITY(player), eye, forward,
		                                   NULL, NULL) == LF_ENTITY(enemy));
	}
}

/* ------------------------------------------------------------------ */
/* the swing state machine                                              */

static void
test_swing_state_machine(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	LfMelee *melee;
	LfPlayer *player;
	MeleeLog log;
	gfloat tick;
	gint fatigue;
	gint frame;

	lf_ts_world_setup(&world);
	session = lf_ts_world_new_session(&world);
	melee = lf_session_get_melee(session);
	player = lf_session_get_player(session);
	watch_melee(melee, &log);

	/* sheathed: no swing; drawing toggles the player's flag */
	g_assert_false(lf_melee_is_ready(melee));
	g_assert_false(lf_melee_attack(melee, LF_SWING_DIRECTION_DOWN));
	g_assert_true(lf_melee_toggle_ready(melee));
	g_assert_true(lf_player_is_weapon_ready(player));
	g_assert_true(lf_melee_is_ready(melee));

	/* bare hands: hand-to-hand, right hand */
	g_assert_cmpint(lf_melee_get_weapon_type(melee), ==, LF_WEAPON_TYPE_MELEE);
	g_assert_null(lf_melee_get_weapon(melee));
	g_assert_false(lf_melee_is_left_hand(melee));

	/* a chop: strike-down, frames 0..4, the hit resolved once at frame 2 */
	fatigue = lf_entity_get_fatigue(LF_ENTITY(player));
	g_assert_true(lf_melee_attack(melee, LF_SWING_DIRECTION_DOWN));
	g_assert_cmpuint(log.swings, ==, 1);
	g_assert_cmpint(log.last_direction, ==, LF_SWING_DIRECTION_DOWN);
	g_assert_true(lf_melee_is_swinging(melee));
	g_assert_cmpint(lf_melee_get_weapon_state(melee), ==, LF_WEAPON_STATE_STRIKE_DOWN);
	g_assert_cmpint(lf_melee_get_frame(melee), ==, 0);
	g_assert_cmpfloat_with_epsilon(lf_melee_get_action_progress(melee), 0.0f, 0.001f);

	/* no second swing and no sheathing while one plays */
	g_assert_false(lf_melee_attack(melee, LF_SWING_DIRECTION_LEFT));
	g_assert_true(lf_melee_toggle_ready(melee));
	g_assert_true(lf_melee_is_ready(melee));

	tick = lf_melee_get_anim_time(lf_entity_get_attribute(LF_ENTITY(player), LF_ATTRIBUTE_SPEED),
	                              LF_WEAPON_TYPE_MELEE, FALSE);
	lf_melee_update(melee, tick * 0.5f);
	g_assert_cmpint(lf_melee_get_frame(melee), ==, 0);
	for (frame = 1; frame < LF_MELEE_STRIKE_FRAMES; frame++) {
		/* 0, 0.25, 0.5 at the hit, 0.75, 1 on the last frame */
		static const gfloat progress[5] = { 0.0f, 0.25f, 0.5f, 0.75f, 1.0f };

		run_frames(melee, tick, 1);
		g_assert_cmpint(lf_melee_get_frame(melee), ==, frame);
		g_assert_cmpuint(log.hits + log.misses, ==, frame >= LF_MELEE_HIT_FRAME ? 1u : 0u);
		g_assert_cmpfloat_with_epsilon(lf_melee_get_action_progress(melee), progress[frame], 0.001f);
	}
	run_frames(melee, tick, 1);
	g_assert_false(lf_melee_is_swinging(melee));
	g_assert_cmpfloat(lf_melee_get_action_progress(melee), <, 0.0f);
	g_assert_cmpint(lf_melee_get_weapon_state(melee), ==, LF_WEAPON_STATE_IDLE);
	g_assert_cmpint(lf_melee_get_frame(melee), ==, 0);

	/* thin air: a miss without a target; the swing tired the player */
	g_assert_cmpuint(log.misses, ==, 1);
	g_assert_null(log.last_target);
	g_assert_cmpint(lf_entity_get_fatigue(LF_ENTITY(player)), ==, fatigue - LF_MELEE_SWING_FATIGUE);

	/* a long frame finishes a whole swing in one update, hit included */
	g_assert_true(lf_melee_attack(melee, LF_SWING_DIRECTION_UP));
	lf_melee_update(melee, tick * 10.0f);
	g_assert_false(lf_melee_is_swinging(melee));
	g_assert_cmpuint(log.misses, ==, 2);

	/* sheathing mid-swing stops it at the next update */
	g_assert_true(lf_melee_attack(melee, LF_SWING_DIRECTION_RIGHT));
	lf_player_set_weapon_ready(player, FALSE);
	lf_melee_update(melee, tick * 0.1f);
	g_assert_false(lf_melee_is_swinging(melee));
	g_assert_cmpuint(log.misses, ==, 2);

	/* bad deltas do not advance anything */
	lf_player_set_weapon_ready(player, TRUE);
	g_assert_true(lf_melee_attack(melee, LF_SWING_DIRECTION_RIGHT));
	lf_melee_update(melee, NAN);
	lf_melee_update(melee, -1.0f);
	g_assert_cmpint(lf_melee_get_frame(melee), ==, 0);

	g_clear_object(&session);
	lf_ts_world_teardown(&world);
}

static void
test_swing_left_unarmed(void)
{
	static const gint expected[] = { 0, 1, 2, 3, 4, 2, 1 };
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	LfMelee *melee;
	MeleeLog log;
	gfloat tick;
	guint i;

	lf_ts_world_setup(&world);
	session = lf_ts_world_new_session(&world);
	melee = lf_session_get_melee(session);
	watch_melee(melee, &log);
	lf_melee_toggle_ready(melee);

	/* DFU's hand-to-hand left swing: 0 1 2 3 4 2 1 0, one hit.
	 * The progress keeps climbing through the repeated frames, so a
	 * body lunges once: 0.5 is the first frame 2. */
	tick = lf_melee_get_anim_time(50, LF_WEAPON_TYPE_MELEE, FALSE);
	g_assert_cmpfloat(lf_melee_get_action_progress(melee), <, 0.0f);
	g_assert_true(lf_melee_attack(melee, LF_SWING_DIRECTION_LEFT));
	for (i = 0; i < G_N_ELEMENTS(expected); i++) {
		static const gfloat progress[] = { 0.0f, 0.25f, 0.5f, 0.6f, 0.7f, 0.8f, 0.9f };

		run_frames(melee, tick, 1);
		g_assert_true(lf_melee_is_swinging(melee));
		g_assert_cmpint(lf_melee_get_frame(melee), ==, expected[i]);
		g_assert_cmpfloat_with_epsilon(lf_melee_get_action_progress(melee), progress[i], 0.001f);
	}
	run_frames(melee, tick, 1);
	g_assert_false(lf_melee_is_swinging(melee));
	g_assert_cmpfloat(lf_melee_get_action_progress(melee), <, 0.0f);
	g_assert_cmpuint(log.hits + log.misses, ==, 1);

	g_clear_object(&session);
	lf_ts_world_teardown(&world);
}

/* ------------------------------------------------------------------ */
/* input modes                                                          */

static void
test_input_vanilla(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	LfMelee *melee;
	MeleeLog log;

	lf_ts_world_setup(&world);
	set_swing_mode(world.config, LF_WEAPON_SWING_MODE_VANILLA);
	session = lf_ts_world_new_session(&world);
	melee = lf_session_get_melee(session);
	watch_melee(melee, &log);

	/* the first press draws the weapon and swings nothing */
	lf_melee_set_attack_held(melee, TRUE);
	g_assert_true(lf_melee_is_ready(melee));
	lf_melee_add_gesture(melee, 0.0f, 100.0f, 1000.0f);
	lf_melee_update(melee, 0.01f);
	g_assert_cmpuint(log.swings, ==, 0);
	lf_melee_set_attack_held(melee, FALSE);

	/* held: a drag shorter than the threshold does nothing */
	lf_melee_set_attack_held(melee, TRUE);
	lf_melee_add_gesture(melee, 0.0f, 2.0f, 1000.0f);
	lf_melee_update(melee, 0.01f);
	g_assert_cmpuint(log.swings, ==, 0);

	/* ... a longer one downwards chops (screen y grows down) */
	lf_melee_add_gesture(melee, 0.0f, 10.0f, 1000.0f);
	lf_melee_update(melee, 0.0f);
	g_assert_cmpuint(log.swings, ==, 1);
	g_assert_cmpint(log.last_direction, ==, LF_SWING_DIRECTION_DOWN);
	g_assert_cmpint(lf_melee_get_weapon_state(melee), ==, LF_WEAPON_STATE_STRIKE_DOWN);

	/* gestures during a swing are ignored; after it a drag right swings right */
	lf_melee_add_gesture(melee, -500.0f, 0.0f, 1000.0f);
	lf_melee_update(melee, 5.0f);
	g_assert_false(lf_melee_is_swinging(melee));
	lf_melee_add_gesture(melee, 50.0f, 0.0f, 1000.0f);
	lf_melee_update(melee, 0.0f);
	g_assert_cmpint(log.last_direction, ==, LF_SWING_DIRECTION_RIGHT);
	lf_melee_update(melee, 5.0f);

	/* the trail forgets points older than a second */
	lf_melee_add_gesture(melee, 0.0f, -4.0f, 1000.0f);
	lf_melee_update(melee, 0.6f);
	lf_melee_update(melee, 0.6f);
	lf_melee_add_gesture(melee, 0.0f, -2.0f, 1000.0f);
	lf_melee_update(melee, 0.0f);
	g_assert_cmpuint(log.swings, ==, 2);

	/* higher sensitivity: the same short drag swings (upwards) */
	g_object_set(world.config, "controls-weapon-sensitivity", 4.0, NULL);
	lf_melee_add_gesture(melee, 0.0f, -2.0f, 1000.0f);
	lf_melee_update(melee, 0.0f);
	g_assert_cmpuint(log.swings, ==, 3);
	g_assert_cmpint(log.last_direction, ==, LF_SWING_DIRECTION_UP);
	lf_melee_update(melee, 5.0f);

	/* releasing clears the trail; gestures without attack held are ignored */
	lf_melee_add_gesture(melee, 0.0f, 3.0f, 1000.0f);
	lf_melee_set_attack_held(melee, FALSE);
	lf_melee_add_gesture(melee, 0.0f, 300.0f, 1000.0f);
	lf_melee_update(melee, 0.0f);
	g_assert_cmpuint(log.swings, ==, 3);

	g_clear_object(&session);
	lf_ts_world_teardown(&world);
}

static void
test_input_click_and_hold(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	LfMelee *melee;
	MeleeLog log;

	lf_ts_world_setup(&world);
	set_swing_mode(world.config, LF_WEAPON_SWING_MODE_CLICK);
	session = lf_ts_world_new_session(&world);
	melee = lf_session_get_melee(session);
	watch_melee(melee, &log);
	lf_melee_toggle_ready(melee);

	/* click: each press one swing in a random direction (up-right .. down-right) */
	lf_melee_set_attack_held(melee, TRUE);
	lf_melee_update(melee, 0.0f);
	g_assert_cmpuint(log.swings, ==, 1);
	g_assert_cmpint(log.last_direction, >=, LF_SWING_DIRECTION_UP_RIGHT);
	g_assert_cmpint(log.last_direction, <=, LF_SWING_DIRECTION_DOWN_RIGHT);
	lf_melee_update(melee, 5.0f);
	lf_melee_update(melee, 0.0f);
	g_assert_cmpuint(log.swings, ==, 1);
	lf_melee_set_attack_held(melee, FALSE);
	lf_melee_set_attack_held(melee, TRUE);
	lf_melee_update(melee, 0.0f);
	g_assert_cmpuint(log.swings, ==, 2);
	lf_melee_update(melee, 5.0f);

	/* hold: holding keeps swinging */
	set_swing_mode(world.config, LF_WEAPON_SWING_MODE_HOLD);
	lf_melee_update(melee, 0.0f);
	g_assert_cmpuint(log.swings, ==, 3);
	lf_melee_update(melee, 5.0f);
	lf_melee_update(melee, 0.0f);
	g_assert_cmpuint(log.swings, ==, 4);
	lf_melee_set_attack_held(melee, FALSE);
	lf_melee_update(melee, 5.0f);
	lf_melee_update(melee, 0.0f);
	g_assert_cmpuint(log.swings, ==, 4);

	g_clear_object(&session);
	lf_ts_world_teardown(&world);
}

static void
test_handedness(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	LfMelee *melee;

	lf_ts_world_setup(&world);
	session = lf_ts_world_new_session(&world);
	melee = lf_session_get_melee(session);

	/* without weapons: fists, mirrored only for the left hand */
	g_object_set(world.config, "controls-handedness", LF_HANDEDNESS_RIGHT, NULL);
	g_assert_false(lf_melee_is_left_hand(melee));
	g_object_set(world.config, "controls-handedness", LF_HANDEDNESS_LEFT, NULL);
	g_assert_true(lf_melee_is_left_hand(melee));
	g_object_set(world.config, "controls-handedness", LF_HANDEDNESS_BY_HAND, NULL);
	g_assert_false(lf_melee_is_left_hand(melee));
	g_object_set(world.config, "controls-handedness", LF_HANDEDNESS_DUAL_WIELD, NULL);
	g_assert_false(lf_melee_is_left_hand(melee));
	g_assert_cmpint(lf_melee_get_weapon_type(melee), ==, LF_WEAPON_TYPE_MELEE);

	/* the hand of a swing stays for the whole swing */
	g_object_set(world.config, "controls-handedness", LF_HANDEDNESS_LEFT, NULL);
	lf_melee_toggle_ready(melee);
	g_assert_true(lf_melee_attack(melee, LF_SWING_DIRECTION_DOWN));
	g_object_set(world.config, "controls-handedness", LF_HANDEDNESS_RIGHT, NULL);
	g_assert_true(lf_melee_is_left_hand(melee));
	lf_melee_update(melee, 5.0f);
	g_assert_false(lf_melee_is_left_hand(melee));

	g_clear_object(&session);
	lf_ts_world_teardown(&world);
}

/* ------------------------------------------------------------------ */
/* hit resolution                                                       */

typedef struct {
	guint   count;
	gchar  *source;
	gint64  attacker;
	gint64  amount;
} DamageLog;

static gboolean
on_damage_hook(
	LfHookEvent *event,
	gpointer     user_data
){
	DamageLog *log;

	log = (DamageLog *)user_data;
	log->count++;
	g_free(log->source);
	log->source = g_strdup(lf_hook_event_get_string(event, "source"));
	log->attacker = lf_hook_event_get_int(event, "attacker-load-id", -1);
	log->amount = lf_hook_event_get_int(event, "amount", -1);
	/* a transform handler: every hit deals one more point */
	lf_hook_event_set_int(event, "amount", log->amount + 1);
	return FALSE;
}

static void
test_hit_resolution(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(LfEnemy) enemy = NULL;
	LfMelee *melee;
	LfPlayer *player;
	MeleeLog log;
	SoundLog sounds;
	DamageLog damage;
	gfloat eye[3];
	gfloat tick;
	guint swings;

	lf_ts_world_setup(&world);
	session = lf_ts_world_new_session(&world);
	melee = lf_session_get_melee(session);
	player = lf_session_get_player(session);
	watch_melee(melee, &log);
	sounds.clips = g_array_new(FALSE, FALSE, sizeof(gint));
	g_signal_connect(session, "sound", G_CALLBACK(on_sound), &sounds);
	memset(&damage, 0, sizeof(damage));
	lf_hook_bus_connect(world.hooks, LF_HOOK_DAMAGE, on_damage_hook, &damage, NULL,
	                    LF_HOOK_PRIORITY_DEFAULT);

	/* an enemy just in front of the eye, looking along +Z */
	lf_session_set_player_look(session, 0.0f, 0.0f);
	lf_player_motor_get_eye_position(lf_session_get_player_motor(session), eye);
	enemy = make_enemy(eye[0], eye[1] - 1.7f, eye[2] + 1.3f);
	lf_enemy_set_hostile(enemy, FALSE);
	lf_entity_manager_add(lf_session_get_entities(session), LF_ENTITY(enemy));
	lf_enemy_set_hostile(enemy, TRUE);

	/* one swing: the enemy is the target of the hit or the miss */
	lf_melee_toggle_ready(melee);
	tick = lf_melee_get_anim_time(50, LF_WEAPON_TYPE_MELEE, FALSE);
	g_assert_true(lf_melee_attack(melee, LF_SWING_DIRECTION_DOWN));
	run_frames(melee, tick, LF_MELEE_HIT_FRAME);
	g_assert_cmpuint(log.hits + log.misses, ==, 1);
	g_assert_true(log.last_target == LF_ENTITY(enemy));
	g_assert_true(lf_enemy_is_hostile(enemy));
	run_frames(melee, tick, LF_MELEE_STRIKE_FRAMES);

	/* a miss swings audibly; a hit thuds where it landed */
	if (log.hits == 0)
		g_assert_true(heard(&sounds, LF_COMBAT_CLIP_SWING_HIGH_PITCH));
	else
		g_assert_true(heard(&sounds, LF_COMBAT_CLIP_HIT1 + 2) ||
		              heard(&sounds, LF_COMBAT_CLIP_HIT1 + 3));

	/* swing until it connects: the damage hook sees hand-to-hand from
	 * the player and transforms it */
	g_assert_true(rules_available());
	g_assert_true(damage_available());
	{
		gint before;

		for (swings = 0; swings < 200 && log.hits == 0; swings++) {
			g_assert_true(lf_melee_attack(melee, LF_SWING_DIRECTION_DOWN));
			lf_melee_update(melee, tick * 20.0f);
		}
		g_assert_cmpuint(log.hits, >=, 1);
		g_assert_cmpuint(damage.count, >=, 1);
		g_assert_cmpstr(damage.source, ==, "hand-to-hand");
		g_assert_cmpint(damage.attacker, ==, (gint64)LF_ENTITY_PLAYER_LOAD_ID);
		g_assert_cmpint(log.last_damage, >=, 1);
		before = lf_entity_get_health(LF_ENTITY(enemy));
		g_assert_cmpint(before, <, 30);
	}
	(void)player;

	g_free(damage.source);
	g_array_unref(sounds.clips);
	g_clear_object(&session);
	lf_ts_world_teardown(&world);
}

static void
test_hit_wall_sound(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	LfMelee *melee;
	SoundLog sounds;

	lf_ts_world_setup(&world);
	session = lf_ts_world_new_session(&world);
	melee = lf_session_get_melee(session);
	sounds.clips = g_array_new(FALSE, FALSE, sizeof(gint));
	g_signal_connect(session, "sound", G_CALLBACK(on_sound), &sounds);

	/* the session's empty space: a fist into thin air whooshes */
	lf_melee_toggle_ready(melee);
	g_assert_true(lf_melee_attack(melee, LF_SWING_DIRECTION_UP));
	lf_melee_update(melee, 5.0f);
	g_assert_true(heard(&sounds, LF_COMBAT_CLIP_SWING_HIGH_PITCH));
	g_assert_false(heard(&sounds, LF_COMBAT_CLIP_HIT2));

	g_array_unref(sounds.clips);
	g_clear_object(&session);
	lf_ts_world_teardown(&world);
}

/* ------------------------------------------------------------------ */
/* blood                                                                */

static void
test_blood_pool(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(LfNewGameOptions) options = NULL;
	g_autoptr(GBytes) blood = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *path = NULL;
	LfMelee *melee;
	LfWorld *space;
	LfScene *scene;
	gfloat at[3] = { 1.0f, 1.0f, 1.0f };
	gfloat placed[3];
	guint flats;
	guint i;

	lf_ts_world_setup(&world);
	blood = lf_td_texture_archive(3, 4, 6);
	path = g_build_filename(world.arena2, "TEXTURE.380", NULL);
	g_assert_true(g_file_set_contents(path, (const gchar *)g_bytes_get_data(blood, NULL),
	                                  (gssize)g_bytes_get_size(blood), &error));
	g_assert_no_error(error);
	session = lf_ts_world_new_session(&world);
	melee = lf_session_get_melee(session);
	space = lf_session_get_world(session);

	/* no scene outside a space: nothing */
	g_assert_false(lf_melee_spawn_blood(melee, space, 0, at));

	options = lf_new_game_options_new_from_config(world.config);
	g_assert_true(lf_new_game_start(session, options, &error));
	g_assert_no_error(error);
	scene = lf_world_get_scene(space);
	g_assert_nonnull(scene);
	flats = lf_scene_get_flat_count(scene);

	/* a splash: a new flat centred on the point, shown for one animation */
	g_assert_true(lf_melee_spawn_blood(melee, space, 1, at));
	g_assert_cmpuint(lf_scene_get_flat_count(scene), ==, flats + 1);
	g_assert_cmpuint(lf_melee_get_blood_active(melee), ==, 1);
	g_assert_true(lf_scene_get_flat_visible(scene, flats));
	lf_scene_get_flat(scene, flats, NULL, NULL, placed);
	g_assert_cmpfloat(placed[1], <, at[1]);
	lf_melee_update(melee, 0.25f);
	g_assert_cmpuint(lf_melee_get_blood_active(melee), ==, 1);
	lf_melee_update(melee, 0.5f);
	g_assert_cmpuint(lf_melee_get_blood_active(melee), ==, 0);
	g_assert_false(lf_scene_get_flat_visible(scene, flats));

	/* the next splash of that record reuses the flat */
	at[0] = 2.0f;
	g_assert_true(lf_melee_spawn_blood(melee, space, 1, at));
	g_assert_cmpuint(lf_scene_get_flat_count(scene), ==, flats + 1);
	g_assert_true(lf_scene_get_flat_visible(scene, flats));
	lf_scene_get_flat(scene, flats, NULL, NULL, placed);
	g_assert_cmpfloat_with_epsilon(placed[0], 2.0f, 1e-5f);

	/* at most LF_COMBAT_BLOOD_MAX at once per record */
	for (i = 1; i < LF_COMBAT_BLOOD_MAX; i++)
		g_assert_true(lf_melee_spawn_blood(melee, space, 1, at));
	g_assert_false(lf_melee_spawn_blood(melee, space, 1, at));
	g_assert_cmpuint(lf_melee_get_blood_active(melee), ==, LF_COMBAT_BLOOD_MAX);

	/* a record the archive lacks, a negative index: nothing */
	g_assert_false(lf_melee_spawn_blood(melee, space, 7, at));
	g_assert_false(lf_melee_spawn_blood(melee, space, -1, at));

	g_clear_object(&session);
	lf_ts_world_teardown(&world);
}

/* ------------------------------------------------------------------ */
/* death                                                                */

typedef struct {
	guint     count;
	gint64    killer;
	gchar    *killer_name;
	gdouble   x;
	GObject  *subject;
} DeathLog;

static gboolean
on_player_died_hook(
	LfHookEvent *event,
	gpointer     user_data
){
	DeathLog *log;

	log = (DeathLog *)user_data;
	log->count++;
	log->killer = lf_hook_event_get_int(event, "killer-load-id", -1);
	g_free(log->killer_name);
	log->killer_name = g_strdup(lf_hook_event_get_string(event, "killer-name"));
	log->x = lf_hook_event_get_double(event, "x", -1.0);
	log->subject = (GObject *)lf_hook_event_get_subject(event);
	return FALSE;
}

static void
on_session_player_died(
	LfSession *session,
	LfEntity  *killer,
	gpointer   user_data
){
	(void)session;
	*(LfEntity **)user_data = killer;
}

static void
test_death_enemy(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(LfEnemy) enemy = NULL;
	LfLootSystem *loot;
	LfContainer *corpse;
	SoundLog sounds;
	gfloat position[3];
	guint containers;

	lf_ts_world_setup(&world);
	session = lf_ts_world_new_session(&world);
	loot = lf_session_get_loot(session);
	sounds.clips = g_array_new(FALSE, FALSE, sizeof(gint));
	g_signal_connect(session, "sound", G_CALLBACK(on_sound), &sounds);

	enemy = make_enemy(3.0f, 0.5f, -2.0f);
	lf_entity_manager_add(lf_session_get_entities(session), LF_ENTITY(enemy));
	containers = lf_loot_system_get_count(loot);

	/* death: a corpse container at the body with its load id, the thud */
	lf_death_handle(session, LF_ENTITY(enemy), LF_ENTITY(lf_session_get_player(session)));
	corpse = lf_enemy_get_corpse(enemy);
	g_assert_nonnull(corpse);
	g_assert_cmpuint(lf_loot_system_get_count(loot), ==, containers + 1);
	g_assert_true(lf_loot_system_find(loot, lf_entity_get_load_id(LF_ENTITY(enemy))) == corpse);
	g_assert_cmpint(lf_container_get_kind(corpse), ==, LF_CONTAINER_KIND_CORPSE);
	g_assert_true(lf_container_get_entity(corpse) == LF_ENTITY(enemy));
	lf_container_get_position(corpse, position);
	g_assert_cmpfloat_with_epsilon(position[0], 3.0f, 1e-5f);
	g_assert_cmpfloat_with_epsilon(position[2], -2.0f, 1e-5f);
	g_assert_true(heard(&sounds, LF_COMBAT_CLIP_BODY_FALL));
	g_assert_true(sounds.positional);
	g_assert_cmpfloat_with_epsilon(sounds.x, 3.0f, 1e-5f);

	/* a second death report keeps the one corpse */
	lf_death_handle(session, LF_ENTITY(enemy), NULL);
	g_assert_cmpuint(lf_loot_system_get_count(loot), ==, containers + 1);
	g_assert_true(lf_enemy_get_corpse(enemy) == corpse);

	/* the session reports deaths of managed entities itself */
	{
		g_autoptr(LfEnemy) other = NULL;

		other = make_enemy(-3.0f, 0.0f, 0.0f);
		lf_entity_set_load_id(LF_ENTITY(other), G_GUINT64_CONSTANT(4343));
		lf_entity_manager_add(lf_session_get_entities(session), LF_ENTITY(other));
		g_signal_emit_by_name(other, "died", NULL);
		g_assert_nonnull(lf_enemy_get_corpse(other));
		g_assert_cmpuint(lf_loot_system_get_count(loot), ==, containers + 2);
		g_assert_false(lf_session_is_player_dead(session));
	}

	g_array_unref(sounds.clips);
	g_clear_object(&session);
	lf_ts_world_teardown(&world);
}

static void
test_death_player(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(LfEnemy) killer = NULL;
	LfEntity *reported;
	LfPlayer *player;
	LfMelee *melee;
	DeathLog deaths;
	SoundLog sounds;
	guint id;

	lf_ts_world_setup(&world);
	session = lf_ts_world_new_session(&world);
	player = lf_session_get_player(session);
	melee = lf_session_get_melee(session);
	memset(&deaths, 0, sizeof(deaths));
	deaths.killer = -2;
	id = lf_hook_bus_connect(world.hooks, LF_HOOK_PLAYER_DIED, on_player_died_hook, &deaths, NULL,
	                    LF_HOOK_PRIORITY_DEFAULT);
	sounds.clips = g_array_new(FALSE, FALSE, sizeof(gint));
	g_signal_connect(session, "sound", G_CALLBACK(on_sound), &sounds);
	reported = NULL;
	g_signal_connect(session, "player-died", G_CALLBACK(on_session_player_died), &reported);
	lf_melee_toggle_ready(melee);

	/* lf_death_handle() alone: the hook with the killer, the death cry */
	killer = make_enemy(0.0f, 0.0f, 1.0f);
	lf_death_handle(session, LF_ENTITY(player), LF_ENTITY(killer));
	g_assert_cmpuint(deaths.count, ==, 1);
	g_assert_cmpint(deaths.killer, ==, 4242);
	g_assert_cmpstr(deaths.killer_name, ==, "Test Rat");
	g_assert_true(deaths.subject == G_OBJECT(player));
	g_assert_true(heard(&sounds, LF_COMBAT_CLIP_PLAYER_DEATH));

	/* no killer: no killer fields */
	lf_death_handle(session, LF_ENTITY(player), NULL);
	g_assert_cmpuint(deaths.count, ==, 2);
	g_assert_cmpint(deaths.killer, ==, -1);
	g_assert_null(deaths.killer_name);

	/* the died signal through the session: hook, dead flag, session signal */
	g_assert_false(lf_session_is_player_dead(session));
	g_signal_emit_by_name(player, "died", LF_ENTITY(killer));
	g_assert_cmpuint(deaths.count, ==, 3);
	g_assert_true(lf_session_is_player_dead(session));
	g_assert_true(reported == LF_ENTITY(killer));

	/* the dead fight no more */
	g_assert_false(lf_melee_attack(melee, LF_SWING_DIRECTION_DOWN));
	g_assert_true(lf_melee_toggle_ready(melee));
	lf_session_step(session, 0.1);
	g_assert_false(lf_melee_is_swinging(melee));

	lf_hook_bus_disconnect(world.hooks, id);
	g_free(deaths.killer_name);
	g_array_unref(sounds.clips);
	g_clear_object(&session);
	lf_ts_world_teardown(&world);
}

/* with U3.3 merged: damage to 0 kills, through every stage */
static void
test_death_by_damage(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(LfEnemy) enemy = NULL;
	LfPlayer *player;
	DeathLog deaths;

	g_assert_true(damage_available());

	lf_ts_world_setup(&world);
	session = lf_ts_world_new_session(&world);
	player = lf_session_get_player(session);
	memset(&deaths, 0, sizeof(deaths));
	lf_hook_bus_connect(world.hooks, LF_HOOK_PLAYER_DIED, on_player_died_hook, &deaths, NULL,
	                    LF_HOOK_PRIORITY_DEFAULT);

	/* an enemy killed by damage leaves its corpse */
	enemy = make_enemy(0.0f, 0.0f, 2.0f);
	lf_entity_manager_add(lf_session_get_entities(session), LF_ENTITY(enemy));
	lf_entity_damage(LF_ENTITY(enemy), 100, LF_DAMAGE_SOURCE_MELEE, LF_ENTITY(player));
	g_assert_true(lf_entity_is_dead(LF_ENTITY(enemy)));
	g_assert_nonnull(lf_enemy_get_corpse(enemy));

	/* enemy-to-player damage: the player dies once */
	lf_entity_set_max_health(LF_ENTITY(player), 20);
	lf_entity_set_health(LF_ENTITY(player), 20);
	lf_entity_damage(LF_ENTITY(player), 5, LF_DAMAGE_SOURCE_MELEE, LF_ENTITY(enemy));
	g_assert_false(lf_session_is_player_dead(session));
	lf_entity_damage(LF_ENTITY(player), 50, LF_DAMAGE_SOURCE_MELEE, LF_ENTITY(enemy));
	g_assert_true(lf_session_is_player_dead(session));
	g_assert_cmpuint(deaths.count, ==, 1);
	g_assert_cmpint(deaths.killer, ==, 4242);
	lf_entity_damage(LF_ENTITY(player), 50, LF_DAMAGE_SOURCE_MELEE, LF_ENTITY(enemy));
	g_assert_cmpuint(deaths.count, ==, 1);

	g_free(deaths.killer_name);
	g_clear_object(&session);
	lf_ts_world_teardown(&world);
}

/* ------------------------------------------------------------------ */
/* camera recoil                                                        */

static void
target_of(
	LfCameraRig *rig,
	gfloat      *direction
){
	gfloat eye[3];
	gfloat target[3];
	guint i;

	lf_camera_rig_get_eye(rig, eye);
	lf_camera_rig_get_target(rig, target);
	for (i = 0; i < 3; i++)
		direction[i] = target[i] - eye[i];
}

static gfloat
angle_between(
	const gfloat *a,
	const gfloat *b
){
	gfloat dot;

	dot = a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
	return acosf(CLAMP(dot, -1.0f, 1.0f)) * 180.0f / (gfloat)G_PI;
}

static void
test_recoil(void)
{
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(LfCameraRig) rig = NULL;
	LfRigInput input;
	gfloat rest[3];
	gfloat now[3];
	gfloat yaw;
	gfloat pitch;
	gfloat largest;
	guint i;

	config = lf_config_new();
	rig = lf_camera_rig_new(config, NULL);
	lf_camera_rig_set_mode(rig, LF_CAMERA_MODE_FIRST_PERSON);
	lf_camera_rig_set_body_driven(rig, TRUE);
	lf_camera_rig_set_look(rig, 30.0f, 5.0f);
	memset(&input, 0, sizeof(input));
	target_of(rig, rest);

	/* off, tiny hits and nonsense do nothing */
	lf_camera_rig_add_recoil(rig, LF_CAMERA_RECOIL_OFF, 0.5f);
	lf_camera_rig_add_recoil(rig, LF_CAMERA_RECOIL_HIGH, 0.01f);
	lf_camera_rig_add_recoil(rig, LF_CAMERA_RECOIL_HIGH, NAN);
	lf_camera_rig_update(rig, &input, 0.1f);
	target_of(rig, now);
	g_assert_cmpfloat(angle_between(rest, now), <, 1e-3f);

	/* a heavy hit sways the view, never the look, and settles */
	lf_camera_rig_add_recoil(rig, LF_CAMERA_RECOIL_VERY_HIGH, 0.5f);
	largest = 0.0f;
	for (i = 0; i < 40; i++) {
		lf_camera_rig_update(rig, &input, 0.05f);
		target_of(rig, now);
		largest = MAX(largest, angle_between(rest, now));
		lf_camera_rig_get_look(rig, &yaw, &pitch);
		g_assert_cmpfloat_with_epsilon(yaw, 30.0f, 1e-4f);
		g_assert_cmpfloat_with_epsilon(pitch, 5.0f, 1e-4f);
	}
	g_assert_cmpfloat(largest, >, 1.0f);
	g_assert_cmpfloat(largest, <, 50.0f);
	for (i = 0; i < 200; i++)
		lf_camera_rig_update(rig, &input, 0.05f);
	target_of(rig, now);
	g_assert_cmpfloat(angle_between(rest, now), <, 1e-3f);

	/* low sways less than very high for the same hit */
	{
		gfloat low_peak;

		lf_camera_rig_add_recoil(rig, LF_CAMERA_RECOIL_LOW, 0.5f);
		low_peak = 0.0f;
		for (i = 0; i < 40; i++) {
			lf_camera_rig_update(rig, &input, 0.05f);
			target_of(rig, now);
			low_peak = MAX(low_peak, angle_between(rest, now));
		}
		g_assert_cmpfloat(low_peak, >, 0.0f);
		g_assert_cmpfloat(low_peak, <, largest);
	}

	/* third person is not swayed */
	for (i = 0; i < 200; i++)
		lf_camera_rig_update(rig, &input, 0.05f);
	lf_camera_rig_set_mode(rig, LF_CAMERA_MODE_THIRD_PERSON);
	target_of(rig, rest);
	lf_camera_rig_add_recoil(rig, LF_CAMERA_RECOIL_VERY_HIGH, 0.9f);
	lf_camera_rig_update(rig, &input, 0.1f);
	target_of(rig, now);
	g_assert_cmpfloat(angle_between(rest, now), <, 1e-3f);
}

/* ------------------------------------------------------------------ */
/* weapon view                                                          */

static void
test_weapon_anims(void)
{
	const LfWeaponAnim *anim;

	/* hand-to-hand: idle right with 15% offset, strikes centred */
	anim = lf_weapon_view_get_anim(LF_WEAPON_TYPE_MELEE, LF_WEAPON_STATE_IDLE);
	g_assert_cmpint(anim->record, ==, 0);
	g_assert_cmpint(anim->frames, ==, 1);
	g_assert_cmpint(anim->align, ==, LF_WEAPON_ALIGN_RIGHT);
	g_assert_cmpfloat_with_epsilon(anim->offset, 0.15f, 1e-6f);
	anim = lf_weapon_view_get_anim(LF_WEAPON_TYPE_MELEE, LF_WEAPON_STATE_STRIKE_LEFT);
	g_assert_cmpint(anim->record, ==, 3);
	g_assert_cmpint(anim->frames, ==, LF_MELEE_STRIKE_FRAMES);
	g_assert_cmpint(anim->align, ==, LF_WEAPON_ALIGN_CENTER);

	/* general weapons: right strikes align left */
	anim = lf_weapon_view_get_anim(LF_WEAPON_TYPE_LONG_BLADE, LF_WEAPON_STATE_STRIKE_RIGHT);
	g_assert_cmpint(anim->record, ==, 4);
	g_assert_cmpint(anim->align, ==, LF_WEAPON_ALIGN_LEFT);
	anim = lf_weapon_view_get_anim(LF_WEAPON_TYPE_DAGGER_MAGIC, LF_WEAPON_STATE_IDLE);
	g_assert_cmpfloat_with_epsilon(anim->offset, 0.04f, 1e-6f);
	anim = lf_weapon_view_get_anim(LF_WEAPON_TYPE_STAFF, LF_WEAPON_STATE_STRIKE_LEFT);
	g_assert_cmpint(anim->align, ==, LF_WEAPON_ALIGN_CENTER);

	/* the magic battle axe's rotated records */
	anim = lf_weapon_view_get_anim(LF_WEAPON_TYPE_BATTLEAXE_MAGIC, LF_WEAPON_STATE_STRIKE_LEFT);
	g_assert_cmpint(anim->record, ==, 4);
	anim = lf_weapon_view_get_anim(LF_WEAPON_TYPE_BATTLEAXE_MAGIC, LF_WEAPON_STATE_STRIKE_DOWN_RIGHT);
	g_assert_cmpint(anim->record, ==, 3);

	/* the bow has one record; werecreatures their own rows */
	anim = lf_weapon_view_get_anim(LF_WEAPON_TYPE_BOW, LF_WEAPON_STATE_STRIKE_DOWN);
	g_assert_cmpint(anim->record, ==, 0);
	g_assert_cmpint(anim->frames, ==, 7);
	anim = lf_weapon_view_get_anim(LF_WEAPON_TYPE_WERECREATURE, LF_WEAPON_STATE_STRIKE_UP);
	g_assert_cmpint(anim->align, ==, LF_WEAPON_ALIGN_LEFT);
	g_assert_cmpfloat_with_epsilon(anim->offset, 0.2f, 1e-6f);

	/* out-of-range states fall back to idle */
	anim = lf_weapon_view_get_anim(LF_WEAPON_TYPE_MACE, (LfWeaponState)42);
	g_assert_cmpint(anim->record, ==, 0);
}

static void
test_weapon_layout(void)
{
	const LfWeaponAnim *idle;
	const LfWeaponAnim *strike;
	const LfWeaponAnim *right;
	gfloat rect[4];

	/* a 100x80 frame on a 640x400 window: twice the classic size */
	idle = lf_weapon_view_get_anim(LF_WEAPON_TYPE_MELEE, LF_WEAPON_STATE_IDLE);
	lf_weapon_view_layout(idle, LF_WEAPON_STATE_IDLE, FALSE, 100, 80, 640.0f, 400.0f, rect);
	g_assert_cmpfloat_with_epsilon(rect[2], 200.0f, 1e-3f);
	g_assert_cmpfloat_with_epsilon(rect[3], 160.0f, 1e-3f);
	g_assert_cmpfloat_with_epsilon(rect[0], 640.0f * 0.85f - 200.0f, 1e-3f);
	g_assert_cmpfloat_with_epsilon(rect[1], 240.0f, 1e-3f);

	/* the left hand: mirrored and moved to the left edge */
	g_assert_true(lf_weapon_view_is_flipped(LF_WEAPON_STATE_IDLE, TRUE));
	lf_weapon_view_layout(idle, LF_WEAPON_STATE_IDLE, TRUE, 100, 80, 640.0f, 400.0f, rect);
	g_assert_cmpfloat_with_epsilon(rect[0], 640.0f * 0.15f, 1e-3f);

	/* centred strikes; widescreen stretches horizontally */
	strike = lf_weapon_view_get_anim(LF_WEAPON_TYPE_MELEE, LF_WEAPON_STATE_STRIKE_DOWN);
	lf_weapon_view_layout(strike, LF_WEAPON_STATE_STRIKE_DOWN, FALSE, 160, 100,
	                      1920.0f, 1080.0f, rect);
	g_assert_cmpfloat_with_epsilon(rect[2], 960.0f, 1e-2f);
	g_assert_cmpfloat_with_epsilon(rect[3], 540.0f, 1e-2f);
	g_assert_cmpfloat_with_epsilon(rect[0], 480.0f, 1e-2f);
	g_assert_cmpfloat_with_epsilon(rect[1], 540.0f, 1e-2f);

	/* only idle, down and up strikes mirror */
	g_assert_false(lf_weapon_view_is_flipped(LF_WEAPON_STATE_STRIKE_LEFT, TRUE));
	g_assert_false(lf_weapon_view_is_flipped(LF_WEAPON_STATE_IDLE, FALSE));
	g_assert_true(lf_weapon_view_is_flipped(LF_WEAPON_STATE_STRIKE_UP, TRUE));
	right = lf_weapon_view_get_anim(LF_WEAPON_TYPE_LONG_BLADE, LF_WEAPON_STATE_STRIKE_DOWN_LEFT);
	lf_weapon_view_layout(right, LF_WEAPON_STATE_STRIKE_DOWN_LEFT, TRUE, 50, 50, 320.0f, 200.0f, rect);
	g_assert_cmpfloat_with_epsilon(rect[0], 270.0f, 1e-3f);
}

static void
test_weapon_metals(void)
{
	guint8 pixels[20];
	const guint8 *iron;
	guint i;

	/* steel and no material keep the file's colours */
	g_assert_null(lf_weapon_view_metal_table(-1));
	g_assert_null(lf_weapon_view_metal_table(1));
	g_assert_null(lf_weapon_view_metal_table(10));

	iron = lf_weapon_view_metal_table(0);
	g_assert_nonnull(iron);
	g_assert_cmpuint(iron[0], ==, 0x77);
	g_assert_cmpuint(lf_weapon_view_metal_table(9)[15], ==, 0xFE);

	/* only 0x70..0x7F are swapped */
	for (i = 0; i < G_N_ELEMENTS(pixels); i++)
		pixels[i] = (guint8)(0x68 + i);
	lf_weapon_view_apply_metal(pixels, G_N_ELEMENTS(pixels), iron);
	g_assert_cmpuint(pixels[0], ==, 0x68);
	g_assert_cmpuint(pixels[7], ==, 0x6F);
	g_assert_cmpuint(pixels[8], ==, 0x77);
	g_assert_cmpuint(pixels[9], ==, 0x78);
	g_assert_cmpuint(pixels[10], ==, 0x57);
	g_assert_cmpuint(pixels[19], ==, iron[0x7B - 0x70]);
	lf_weapon_view_apply_metal(pixels, G_N_ELEMENTS(pixels), NULL);
	g_assert_cmpuint(pixels[8], ==, 0x77);
}

static void
test_weapon_view_state(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(LfWeaponView) view = NULL;
	LfMelee *melee;

	lf_ts_world_setup(&world);
	session = lf_ts_world_new_session(&world);
	melee = lf_session_get_melee(session);
	view = lf_weapon_view_new(world.config, lf_session_get_assets(session));

	/* sheathed or hidden: drawing is a no-op without a GPU */
	lf_weapon_view_update(view, melee, 0.016f, TRUE);
	lf_weapon_view_draw(view, 640, 400);
	lf_weapon_view_set_visible(view, FALSE);
	lf_melee_toggle_ready(melee);
	lf_weapon_view_update(view, melee, 0.016f, TRUE);
	lf_weapon_view_draw(view, 640, 400);

	/* drawn, visible, but the fixture has no WEAPON10.CIF: one debug
	 * line, nothing drawn, no GPU touched */
	lf_weapon_view_set_visible(view, TRUE);
	lf_weapon_view_draw(view, 640, 400);
	lf_weapon_view_draw(view, 0, 0);
	lf_weapon_view_draw(view, 640, 400);
	lf_weapon_view_release_gpu(view);

	g_clear_object(&view);
	g_clear_object(&session);
	lf_ts_world_teardown(&world);
}

/* ------------------------------------------------------------------ */
/* lf.player combat functions                                           */

static void
test_script_functions(void)
{
	static const gchar source[] =
		"before = lf.player.weapon_ready()\n"
		"drawn = lf.player.ready_weapon(true)\n"
		"still = lf.player.ready_weapon(true)\n"
		"started = lf.player.attack('down')\n"
		"again = lf.player.attack()\n"
		"local ok = pcall(lf.player.attack, 'sideways')\n"
		"bad_rejected = not ok\n"
		"health = lf.player.health()\n"
		"max_health = lf.player.max_health()\n"
		"dead = lf.player.dead()\n"
		"assert(lf_player_attack == lf.player.attack)\n";
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(LfModHost) host = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *dir = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *owner = NULL;
	LrgScripting *scripting;
	GValue value = G_VALUE_INIT;

	if (!lrg_scripting_manager_is_available(lrg_scripting_manager_get_default(),
	                                        LRG_SCRIPT_LANGUAGE_LUA)) {
		g_test_skip("the lua scripting backend is not built into libregnum");
		return;
	}

	lf_ts_world_setup(&world);
	session = lf_ts_world_new_session(&world);
	host = lf_mod_host_new(world.config, world.hooks, NULL);
	lf_mod_host_set_session(host, session);

	dir = g_build_filename(g_get_user_data_dir(), "scripts", NULL);
	g_assert_cmpint(g_mkdir_with_parents(dir, 0700), ==, 0);
	path = g_build_filename(dir, "combat.lua", NULL);
	g_assert_true(g_file_set_contents(path, source, -1, &error));
	owner = lf_mod_host_load_script_file(host, path, &error);
	if (owner == NULL)
		g_error("combat.lua failed to load: %s", error->message);
	scripting = LRG_SCRIPTING(lf_mod_host_get_scripting(host, owner));

#define CHECK_BOOL(name, expected) \
	g_assert_true(lrg_scripting_get_global(scripting, (name), &value, &error)); \
	g_assert_true(G_VALUE_HOLDS_BOOLEAN(&value)); \
	g_assert_cmpint(g_value_get_boolean(&value), ==, (expected)); \
	g_value_unset(&value)

	CHECK_BOOL("before", FALSE);
	CHECK_BOOL("drawn", TRUE);
	CHECK_BOOL("still", TRUE);
	CHECK_BOOL("started", TRUE);
	CHECK_BOOL("again", FALSE);
	CHECK_BOOL("bad_rejected", TRUE);
	CHECK_BOOL("dead", FALSE);
#undef CHECK_BOOL

	g_assert_true(lrg_scripting_get_global(scripting, "health", &value, &error));
	g_assert_cmpint(g_value_get_int64(&value), ==,
	                lf_entity_get_health(LF_ENTITY(lf_session_get_player(session))));
	g_value_unset(&value);
	g_assert_true(lrg_scripting_get_global(scripting, "max_health", &value, &error));
	g_assert_cmpint(g_value_get_int64(&value), ==,
	                lf_entity_get_max_health(LF_ENTITY(lf_session_get_player(session))));
	g_value_unset(&value);

	/* the script's swing is the session's */
	g_assert_true(lf_melee_is_swinging(lf_session_get_melee(session)));
	g_assert_cmpint(lf_melee_get_weapon_state(lf_session_get_melee(session)), ==,
	                LF_WEAPON_STATE_STRIKE_DOWN);

	g_clear_object(&host);
	g_clear_object(&session);
	lf_ts_world_teardown(&world);
}

int
main(
	int    argc,
	char **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/combat/melee/gesture-sectors", test_gesture_sectors);
	g_test_add_func("/combat/melee/back-facing", test_back_facing);
	g_test_add_func("/combat/melee/timing-and-sounds", test_timing_and_sounds);
	g_test_add_func("/combat/hit/target-selection", test_target_selection);
	g_test_add_func("/combat/hit/behind-wall", test_target_behind_wall);
	g_test_add_func("/combat/hit/resolution", test_hit_resolution);
	g_test_add_func("/combat/hit/thin-air", test_hit_wall_sound);
	g_test_add_func("/combat/swing/state-machine", test_swing_state_machine);
	g_test_add_func("/combat/swing/left-unarmed", test_swing_left_unarmed);
	g_test_add_func("/combat/input/vanilla", test_input_vanilla);
	g_test_add_func("/combat/input/click-and-hold", test_input_click_and_hold);
	g_test_add_func("/combat/input/handedness", test_handedness);
	g_test_add_func("/combat/blood/pool", test_blood_pool);
	g_test_add_func("/combat/death/enemy", test_death_enemy);
	g_test_add_func("/combat/death/player", test_death_player);
	g_test_add_func("/combat/death/by-damage", test_death_by_damage);
	g_test_add_func("/combat/recoil", test_recoil);
	g_test_add_func("/combat/weapon-view/anims", test_weapon_anims);
	g_test_add_func("/combat/weapon-view/layout", test_weapon_layout);
	g_test_add_func("/combat/weapon-view/metals", test_weapon_metals);
	g_test_add_func("/combat/weapon-view/state", test_weapon_view_state);
	g_test_add_func("/combat/script/player-functions", test_script_functions);

	return g_test_run();
}
