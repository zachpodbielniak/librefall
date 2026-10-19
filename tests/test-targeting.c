/*
 * test-targeting.c - tab targeting: picking, the Tab order, focus,
 * auto-attack, aiming, macros, /assist and the option's keys
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hermetic: sessions run over the synthetic ARENA2 of lf-test-session
 * (G_TEST_OPTION_ISOLATE_DIRS).  Foes are bare LfEnemy instances placed
 * around the player's eye (no mind: they stand still), and the session
 * is not stepped: the targeting and the melee are stepped by hand in the
 * session's own order (pre-update, then the swing), so the timing is
 * exact.  The online half (the realm relays a target by id) is in
 * tests/test-multibox.c, which has the realm fixture.
 */

#include <librefall.h>
#include <libregnum.h>

#include <math.h>
#include <string.h>

#include "combat/lf-combat-private.h"
#include "fixtures/lf-test-session.h"

/* ------------------------------------------------------------------ */
/* helpers                                                            */

typedef struct {
	LfTsWorld   world;
	LfSession  *session;
	LfTargeting *targeting;
	gfloat      eye[3];
	GPtrArray  *foes;     /* LfEnemy, owned */
} Fx;

static void
fx_setup(
	Fx            *f,
	gconstpointer  data
){
	(void)data;
	memset(f, 0, sizeof(*f));
	lf_ts_world_setup(&f->world);
	f->session = lf_ts_world_new_session(&f->world);
	f->targeting = lf_targeting_get_for_session(f->session);
	g_assert_nonnull(f->targeting);
	g_object_set(f->world.config, "combat-tab-targeting", TRUE, NULL);
	lf_session_set_player_look(f->session, 0.0f, 0.0f);
	lf_player_motor_get_eye_position(lf_session_get_player_motor(f->session), f->eye);
	f->foes = g_ptr_array_new_with_free_func(g_object_unref);
}

static void
fx_teardown(
	Fx            *f,
	gconstpointer  data
){
	(void)data;
	g_ptr_array_unref(f->foes);
	g_clear_object(&f->session);
	lf_ts_world_teardown(&f->world);
}

/*
 * a foe at (@right, @ahead) metres from the eye, its feet 1.7 m below
 * the eye (the view looks along +Z: yaw 0)
 */
static LfEnemy *
add_foe(
	Fx          *f,
	const gchar *name,
	guint64      id,
	gfloat       right,
	gfloat       ahead,
	gboolean     hostile
){
	LfEnemy *enemy;
	gfloat feet[3];

	enemy = (LfEnemy *)g_object_new(LF_TYPE_ENEMY, NULL);
	/* @right is +X (forward = (sin yaw, ., cos yaw); the screen's right is -X) */
	feet[0] = f->eye[0] + right;
	feet[1] = f->eye[1] - 1.7f;
	feet[2] = f->eye[2] + ahead;
	lf_entity_set_position(LF_ENTITY(enemy), feet);
	lf_entity_set_name(LF_ENTITY(enemy), name);
	lf_entity_set_load_id(LF_ENTITY(enemy), id);
	lf_entity_set_max_health(LF_ENTITY(enemy), 40);
	lf_entity_set_health(LF_ENTITY(enemy), 40);
	lf_entity_set_level(LF_ENTITY(enemy), 3);
	lf_entity_manager_add(lf_session_get_entities(f->session), LF_ENTITY(enemy));
	lf_enemy_set_hostile(enemy, hostile);
	g_ptr_array_add(f->foes, enemy);
	return enemy;
}

/* the target's id, 0 for none */
static guint64
target_id(Fx *f)
{
	guint64 id;

	if (!lf_targeting_get_target(f->targeting, NULL, &id))
		return 0;
	return id;
}

/* a wall across the view at @ahead metres, 10 m wide */
static LfCollisionWorld *
make_wall(
	const gfloat *eye,
	gfloat        ahead
){
	g_autoptr(LfCollisionGeometry) geometry = NULL;
	g_autoptr(GError) error = NULL;
	LfCollisionWorld *world;
	gfloat a[3];
	gfloat b[3];
	gfloat c[3];
	gfloat d[3];

	a[0] = eye[0] - 1.0f; a[1] = eye[1] - 5.0f; a[2] = eye[2] + ahead;
	b[0] = eye[0] + 1.0f; b[1] = eye[1] - 5.0f; b[2] = eye[2] + ahead;
	c[0] = eye[0] + 1.0f; c[1] = eye[1] + 5.0f; c[2] = eye[2] + ahead;
	d[0] = eye[0] - 1.0f; d[1] = eye[1] + 5.0f; d[2] = eye[2] + ahead;
	geometry = lf_collision_geometry_new();
	lf_collision_geometry_append_triangle(geometry, a, b, c, LF_COLLISION_TAG_STATIC);
	lf_collision_geometry_append_triangle(geometry, a, c, d, LF_COLLISION_TAG_STATIC);
	world = lf_collision_world_new();
	g_assert_true(lf_collision_world_set_static(world, geometry, &error));
	g_assert_no_error(error);
	return world;
}

/* ------------------------------------------------------------------ */
/* pure pieces                                                        */

static void
test_geometry(void)
{
	g_autoptr(LfTargetUnit) unit = NULL;
	gfloat eye[3] = { 0.0f, 1.7f, 0.0f };
	gfloat forward[3] = { 0.0f, 0.0f, 1.0f };
	gfloat ahead[3] = { 0.0f, 0.9f, 5.0f };
	gfloat near_side[3] = { 3.0f, 0.9f, 3.0f };
	gfloat behind[3] = { 0.0f, 0.9f, -2.0f };
	gfloat dir[3] = { 0.0f, 0.0f, 1.0f };
	gfloat up[3] = { 0.0f, 1.0f, 0.0f };
	gdouble angle;
	gdouble a;
	gdouble b;
	gdouble c;
	gfloat distance;

	/* --- the Tab score: distance plus angle; behind after everything --- */
	a = lf_targeting_tab_score(eye, forward, ahead, &angle);
	g_assert_cmpfloat_with_epsilon(angle, 0.0, 1e-6);
	b = lf_targeting_tab_score(eye, forward, near_side, &angle);
	g_assert_cmpfloat_with_epsilon(angle, 45.0, 1e-3);
	c = lf_targeting_tab_score(eye, forward, behind, &angle);
	g_assert_cmpfloat_with_epsilon(angle, 180.0, 1e-3);
	/* 4.3 m at 45 degrees (+6.75) loses to 5.1 m straight ahead */
	g_assert_cmpfloat(a, <, b);
	g_assert_cmpfloat(b, <, c);
	g_assert_cmpfloat(c, >, 1000.0);

	/* --- the click's cylinder --- */
	unit = lf_target_unit_new(LF_TARGET_KIND_ENTITY, 7);
	unit->position[2] = 4.0f;
	g_assert_true(lf_targeting_ray_hits(unit, eye, dir, &distance));
	g_assert_cmpfloat_with_epsilon(distance, 4.0f - unit->radius - 0.15f, 1e-4);
	/* beside it: missed; behind the origin: missed */
	unit->position[0] = 1.0f;
	g_assert_false(lf_targeting_ray_hits(unit, eye, dir, NULL));
	unit->position[0] = 0.0f;
	unit->position[2] = -4.0f;
	g_assert_false(lf_targeting_ray_hits(unit, eye, dir, NULL));
	/* over its head, straight up: missed; standing inside, up: hit */
	unit->position[2] = 4.0f;
	g_assert_false(lf_targeting_ray_hits(unit, eye, up, NULL));
	unit->position[2] = 0.0f;
	unit->position[1] = 0.0f;
	g_assert_true(lf_targeting_ray_hits(unit, eye, up, NULL));

	/* --- the pointer's ray: the middle looks ahead, the right edge at
	 * half the horizontal field of view --- */
	{
		gfloat look_at[3] = { 0.0f, 1.7f, 10.0f };
		gfloat ray[3];
		gdouble half_h;

		g_assert_true(lf_targeting_screen_ray(eye, look_at, 60.0f, 800, 600, 399.5f, 299.5f, ray));
		g_assert_cmpfloat_with_epsilon(ray[2], 1.0f, 1e-4);
		g_assert_true(lf_targeting_screen_ray(eye, look_at, 60.0f, 800, 600, 799.5f, 299.5f, ray));
		half_h = atan(tan(30.0 * G_PI / 180.0) * 800.0 / 600.0) * 180.0 / G_PI;
		/* raylib's right-handed frame: looking along +Z, the screen's
		 * right is -X */
		g_assert_cmpfloat(ray[0], <, 0.0f);
		g_assert_cmpfloat_with_epsilon(atan2(-ray[0], ray[2]) * 180.0 / G_PI, half_h, 0.1);
		/* the top row looks up */
		g_assert_true(lf_targeting_screen_ray(eye, look_at, 60.0f, 800, 600, 399.5f, -0.5f, ray));
		g_assert_cmpfloat_with_epsilon(atan2(ray[1], ray[2]) * 180.0 / G_PI, 30.0, 0.1);
		/* a degenerate view */
		g_assert_false(lf_targeting_screen_ray(eye, eye, 60.0f, 800, 600, 0.0f, 0.0f, ray));
		g_assert_false(lf_targeting_screen_ray(eye, look_at, 60.0f, 0, 600, 0.0f, 0.0f, ray));
	}

	/* --- filters --- */
	unit->reaction = LF_TARGET_REACTION_HOSTILE;
	g_assert_true(lf_target_unit_matches(unit, LF_TARGET_FILTER_HOSTILE));
	g_assert_false(lf_target_unit_matches(unit, LF_TARGET_FILTER_FRIENDLY));
	unit->dead = TRUE;
	g_assert_false(lf_target_unit_matches(unit, LF_TARGET_FILTER_ANY));
}

/* ------------------------------------------------------------------ */
/* Tab                                                                */

static void
test_tab_order(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GPtrArray) order = NULL;
	g_autoptr(LfCollisionWorld) wall = NULL;
	LfEnemy *ally;
	LfEnemy *dead;

	(void)data;
	add_foe(f, "Far Rat", 101, 0.0f, 6.0f, TRUE);        /* straight ahead, 6 m */
	add_foe(f, "Side Orc", 102, 2.5f, 3.0f, TRUE);       /* 40 degrees right, 4 m */
	add_foe(f, "Back Imp", 103, 0.0f, -2.0f, TRUE);      /* behind */
	add_foe(f, "Calm Deer", 104, -1.0f, 4.0f, FALSE);    /* passive: not hostile */
	ally = add_foe(f, "Summoned Ally", 105, 1.0f, 2.0f, FALSE);
	lf_entity_set_team(LF_ENTITY(ally), LF_MOBILE_TEAM_PLAYER_ALLY);
	dead = add_foe(f, "Dead Bat", 106, 0.0f, 2.0f, TRUE);
	lf_entity_set_health(LF_ENTITY(dead), 0);
	add_foe(f, "Far Away", 107, 0.0f, 60.0f, TRUE);       /* beyond Tab's range */

	/* --- in front first by distance and angle, behind last --- */
	order = lf_targeting_order(f->targeting, LF_TARGET_FILTER_HOSTILE);
	g_assert_cmpuint(order->len, ==, 3);
	g_assert_cmpuint(((LfTargetUnit *)g_ptr_array_index(order, 0))->id, ==, 101);
	g_assert_cmpuint(((LfTargetUnit *)g_ptr_array_index(order, 1))->id, ==, 102);
	g_assert_cmpuint(((LfTargetUnit *)g_ptr_array_index(order, 2))->id, ==, 103);
	g_clear_pointer(&order, g_ptr_array_unref);

	/* turning right 40 degrees: the orc is in front, the rat aside */
	lf_session_set_player_look(f->session, 40.0f, 0.0f);
	order = lf_targeting_order(f->targeting, LF_TARGET_FILTER_HOSTILE);
	g_assert_cmpuint(((LfTargetUnit *)g_ptr_array_index(order, 0))->id, ==, 102);
	g_clear_pointer(&order, g_ptr_array_unref);
	lf_session_set_player_look(f->session, 0.0f, 0.0f);

	/* --- Tab cycles, wraps; Shift+Tab goes back --- */
	g_assert_true(lf_targeting_cycle(f->targeting, LF_TARGET_FILTER_HOSTILE, FALSE));
	g_assert_cmpuint(target_id(f), ==, 101);
	g_assert_true(lf_targeting_cycle(f->targeting, LF_TARGET_FILTER_HOSTILE, FALSE));
	g_assert_cmpuint(target_id(f), ==, 102);
	g_assert_true(lf_targeting_cycle(f->targeting, LF_TARGET_FILTER_HOSTILE, FALSE));
	g_assert_cmpuint(target_id(f), ==, 103);
	g_assert_true(lf_targeting_cycle(f->targeting, LF_TARGET_FILTER_HOSTILE, FALSE));
	g_assert_cmpuint(target_id(f), ==, 101);
	g_assert_true(lf_targeting_cycle(f->targeting, LF_TARGET_FILTER_HOSTILE, TRUE));
	g_assert_cmpuint(target_id(f), ==, 103);

	/* --- the friendly variant: the ally, never the player --- */
	g_assert_true(lf_targeting_cycle(f->targeting, LF_TARGET_FILTER_FRIENDLY, FALSE));
	g_assert_cmpuint(target_id(f), ==, 105);
	/* the last target comes back */
	g_assert_true(lf_targeting_target_last(f->targeting));
	g_assert_cmpuint(target_id(f), ==, 103);

	/* --- a wall hides the rat (line of sight) --- */
	wall = make_wall(f->eye, 5.0f);
	lf_player_motor_set_collision_world(lf_session_get_player_motor(f->session), wall);
	order = lf_targeting_order(f->targeting, LF_TARGET_FILTER_HOSTILE);
	g_assert_cmpuint(order->len, ==, 2);
	g_assert_cmpuint(((LfTargetUnit *)g_ptr_array_index(order, 0))->id, ==, 102);
	lf_player_motor_set_collision_world(lf_session_get_player_motor(f->session), NULL);

	/* --- nothing hostile: Tab sets nothing --- */
	lf_entity_manager_clear(lf_session_get_entities(f->session));
	g_assert_false(lf_targeting_cycle(f->targeting, LF_TARGET_FILTER_HOSTILE, FALSE));
}

/* ------------------------------------------------------------------ */
/* the click, Escape, the mouseover                                   */

static void
test_click(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(LfTargetUnit) over = NULL;
	gfloat forward[3] = { 0.0f, 0.0f, 1.0f };
	gfloat aside[3];

	(void)data;
	add_foe(f, "Near Rat", 201, 0.0f, 3.0f, TRUE);
	add_foe(f, "Far Rat", 202, 0.0f, 8.0f, TRUE);

	/* --- the nearest along the crosshair; a second click swings --- */
	g_assert_true(lf_targeting_click(f->targeting, NULL, NULL));
	g_assert_cmpuint(target_id(f), ==, 201);
	g_assert_false(lf_targeting_click(f->targeting, NULL, NULL));
	/* a click into thin air keeps the target (it swings) */
	aside[0] = 1.0f;
	aside[1] = 0.0f;
	aside[2] = 0.0f;
	g_assert_false(lf_targeting_click(f->targeting, f->eye, aside));
	g_assert_cmpuint(target_id(f), ==, 201);
	/* the macro target follows an entity target */
	g_assert_true(lf_macro_runner_get_target(lf_macro_runner_get_for_session(f->session)) ==
	              LF_ENTITY(g_ptr_array_index(f->foes, 0)));

	/* --- the mouseover is what the crosshair shows at the update --- */
	lf_targeting_update(f->targeting, 0.016);
	over = lf_targeting_get_mouseover_unit(f->targeting);
	g_assert_nonnull(over);
	g_assert_cmpuint(over->id, ==, 201);
	(void)forward;

	/* --- Escape: cleared, the macro target too --- */
	g_assert_true(lf_targeting_clear_target(f->targeting));
	g_assert_cmpuint(target_id(f), ==, 0);
	g_assert_null(lf_macro_runner_get_target(lf_macro_runner_get_for_session(f->session)));
	g_assert_false(lf_targeting_clear_target(f->targeting));

	/* --- a dead foe is not picked; the one behind it is --- */
	lf_entity_set_health(LF_ENTITY(g_ptr_array_index(f->foes, 0)), 0);
	g_assert_true(lf_targeting_click(f->targeting, NULL, NULL));
	g_assert_cmpuint(target_id(f), ==, 202);
}

/* ------------------------------------------------------------------ */
/* the focus                                                          */

static void
test_focus(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(LfTargetUnit) focus = NULL;
	LfTargetKind kind;
	guint64 id;
	guint changed;

	(void)data;
	add_foe(f, "Mage", 301, 0.0f, 4.0f, TRUE);
	add_foe(f, "Brute", 302, 1.5f, 5.0f, TRUE);

	g_assert_false(lf_targeting_focus_target(f->targeting));
	g_assert_true(lf_targeting_set_target(f->targeting, LF_TARGET_KIND_ENTITY, 301));
	g_assert_true(lf_targeting_focus_target(f->targeting));
	g_assert_true(lf_targeting_get_focus(f->targeting, &kind, &id));
	g_assert_cmpint(kind, ==, LF_TARGET_KIND_ENTITY);
	g_assert_cmpuint(id, ==, 301);

	/* --- the focus stays across target changes --- */
	g_assert_true(lf_targeting_cycle(f->targeting, LF_TARGET_FILTER_HOSTILE, FALSE));
	g_assert_cmpuint(target_id(f), ==, 302);
	focus = lf_targeting_get_focus_unit(f->targeting);
	g_assert_nonnull(focus);
	g_assert_cmpstr(focus->name, ==, "Mage");
	g_assert_cmpint(focus->reaction, ==, LF_TARGET_REACTION_HOSTILE);
	g_assert_cmpint(focus->level, ==, 3);
	g_assert_cmpfloat_with_epsilon(focus->health, 1.0f, 1e-6);
	g_assert_true(lf_targeting_clear_target(f->targeting));
	g_assert_true(lf_targeting_get_focus(f->targeting, NULL, NULL));

	/* --- /targetfocus --- */
	g_assert_true(lf_targeting_target_focus(f->targeting));
	g_assert_cmpuint(target_id(f), ==, 301);

	/* --- a unit that left the world: target and focus go --- */
	changed = 0;
	lf_entity_manager_remove(lf_session_get_entities(f->session), LF_ENTITY(g_ptr_array_index(f->foes, 0)));
	lf_targeting_update(f->targeting, 0.016);
	g_assert_false(lf_targeting_get_focus(f->targeting, NULL, NULL));
	g_assert_cmpuint(target_id(f), ==, 0);
	g_assert_false(lf_targeting_set_focus(f->targeting, LF_TARGET_KIND_ENTITY, 301));
	(void)changed;

	/* --- clearing --- */
	g_assert_true(lf_targeting_set_focus(f->targeting, LF_TARGET_KIND_ENTITY, 302));
	g_assert_true(lf_targeting_clear_focus(f->targeting));
	g_assert_false(lf_targeting_clear_focus(f->targeting));
}

/* ------------------------------------------------------------------ */
/* auto-attack                                                        */

typedef struct {
	guint swings;
	guint resolved;
	LfEntity *last;
} SwingLog;

static void
on_swing(
	LfMelee *melee,
	gint     direction,
	gpointer user_data
){
	(void)melee;
	(void)direction;
	((SwingLog *)user_data)->swings++;
}

static void
on_resolved(
	LfMelee  *melee,
	LfEntity *target,
	gpointer  user_data
){
	(void)melee;
	((SwingLog *)user_data)->resolved++;
	((SwingLog *)user_data)->last = target;
}

static void
on_hit(
	LfMelee  *melee,
	LfEntity *target,
	gint      damage,
	gpointer  user_data
){
	(void)damage;
	on_resolved(melee, target, user_data);
}

/* @seconds of frames: the targeting's pre-update, then the swing */
static void
run(
	Fx      *f,
	gdouble  seconds
){
	gdouble t;

	for (t = 0.0; t < seconds; t += 1.0 / 60.0) {
		lf_targeting_update(f->targeting, 1.0 / 60.0);
		lf_melee_update(lf_session_get_melee(f->session), 1.0f / 60.0f);
	}
}

static void
test_auto_attack(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfMelee *melee;
	LfEnemy *rat;
	SwingLog log;
	gfloat tick;
	gfloat yaw;
	gfloat pitch;
	guint before;

	(void)data;
	melee = lf_session_get_melee(f->session);
	memset(&log, 0, sizeof(log));
	g_signal_connect(melee, "swing", G_CALLBACK(on_swing), &log);
	g_signal_connect(melee, "hit", G_CALLBACK(on_hit), &log);
	g_signal_connect(melee, "miss", G_CALLBACK(on_resolved), &log);
	rat = add_foe(f, "Rat", 401, 0.0f, 1.3f, TRUE);
	add_foe(f, "Deer", 402, 0.5f, 1.3f, FALSE);

	/* --- refusals: no target, a passive one, the option off --- */
	g_assert_false(lf_targeting_start_attack(f->targeting, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	g_assert_true(lf_targeting_set_target(f->targeting, LF_TARGET_KIND_ENTITY, 402));
	g_assert_false(lf_targeting_start_attack(f->targeting, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	g_assert_true(lf_targeting_set_target(f->targeting, LF_TARGET_KIND_ENTITY, 401));
	g_object_set(f->world.config, "combat-tab-targeting", FALSE, NULL);
	g_assert_false(lf_targeting_start_attack(f->targeting, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_object_set(f->world.config, "combat-tab-targeting", TRUE, NULL);
	g_assert_true(lf_targeting_set_target(f->targeting, LF_TARGET_KIND_ENTITY, 401));

	/* --- on: the weapon comes out, swings follow each other --- */
	g_assert_false(lf_melee_is_ready(melee));
	g_assert_true(lf_targeting_start_attack(f->targeting, &error));
	g_assert_no_error(error);
	g_assert_true(lf_targeting_is_attacking(f->targeting));
	g_assert_true(lf_melee_is_ready(melee));
	run(f, 3.0);
	g_assert_cmpuint(log.swings, >=, 2);
	g_assert_cmpuint(log.swings, ==, lf_targeting_get_swing_count(f->targeting));
	/* Daggerfall's timing: the next swing only when the last ended */
	tick = lf_melee_get_anim_time(lf_entity_get_attribute(LF_ENTITY(lf_session_get_player(f->session)),
	                                                      LF_ATTRIBUTE_SPEED),
	                              LF_WEAPON_TYPE_MELEE, FALSE);
	g_assert_cmpfloat((gfloat)log.swings, <=, 3.0f / (tick * (gfloat)LF_MELEE_STRIKE_FRAMES) + 1.0f);
	/* every swing's hit went to the rat (the deer is next to it) */
	g_assert_cmpuint(log.resolved, >=, 1);
	g_assert_true(log.last == LF_ENTITY(rat));

	/* --- turned away: no swing (not facing) --- */
	lf_session_set_player_look(f->session, 180.0f, 0.0f);
	run(f, 1.0);
	before = log.swings;
	run(f, 1.5);
	g_assert_cmpuint(log.swings, ==, before);
	g_assert_true(lf_targeting_is_attacking(f->targeting));

	/* --- auto-face turns the player back and the swings resume --- */
	g_object_set(f->world.config, "combat-tab-targeting-auto-face", TRUE, NULL);
	run(f, 2.0);
	lf_session_get_player_look(f->session, &yaw, &pitch);
	g_assert_cmpfloat(cosf(yaw * (gfloat)G_PI / 180.0f), >, 0.999f);
	g_assert_cmpuint(log.swings, >, before);
	g_object_set(f->world.config, "combat-tab-targeting-auto-face", FALSE, NULL);

	/* --- the target dies: it stops --- */
	lf_entity_set_health(LF_ENTITY(rat), 0);
	run(f, 0.1);
	g_assert_false(lf_targeting_is_attacking(f->targeting));
	g_assert_cmpstr(lf_targeting_get_stop_reason(f->targeting), ==, "dead");

	/* --- cleared and changed stop it too; /stopattack --- */
	lf_entity_set_health(LF_ENTITY(rat), 40);
	g_assert_true(lf_targeting_start_attack(f->targeting, NULL));
	g_assert_true(lf_targeting_clear_target(f->targeting));
	g_assert_false(lf_targeting_is_attacking(f->targeting));
	g_assert_cmpstr(lf_targeting_get_stop_reason(f->targeting), ==, "cleared");
	g_assert_true(lf_targeting_set_target(f->targeting, LF_TARGET_KIND_ENTITY, 401));
	g_assert_true(lf_targeting_start_attack(f->targeting, NULL));
	g_assert_true(lf_targeting_set_target(f->targeting, LF_TARGET_KIND_ENTITY, 402));
	g_assert_cmpstr(lf_targeting_get_stop_reason(f->targeting), ==, "changed");
	g_assert_true(lf_targeting_set_target(f->targeting, LF_TARGET_KIND_ENTITY, 401));
	g_assert_true(lf_targeting_start_attack(f->targeting, NULL));
	g_assert_true(lf_targeting_stop_attack(f->targeting, NULL));
	g_assert_cmpstr(lf_targeting_get_stop_reason(f->targeting), ==, "stopped");
	g_assert_false(lf_targeting_stop_attack(f->targeting, NULL));

	/* --- the option turned off stops it --- */
	g_assert_true(lf_targeting_start_attack(f->targeting, NULL));
	g_object_set(f->world.config, "combat-tab-targeting", FALSE, NULL);
	run(f, 0.05);
	g_assert_false(lf_targeting_is_attacking(f->targeting));
}

/* ------------------------------------------------------------------ */
/* aiming                                                             */

static void
test_aim(
	Fx            *f,
	gconstpointer  data
){
	LfMelee *melee;
	LfEnemy *wide;
	SwingLog log;
	gfloat forward[3] = { 0.0f, 0.0f, 1.0f };
	gfloat dir[3];
	gfloat tick;
	guint i;

	(void)data;
	melee = lf_session_get_melee(f->session);
	memset(&log, 0, sizeof(log));
	g_signal_connect(melee, "hit", G_CALLBACK(on_hit), &log);
	g_signal_connect(melee, "miss", G_CALLBACK(on_resolved), &log);

	/* a foe 50 degrees off the view, within reach: outside the classic
	 * swing's 40 degree arc */
	wide = add_foe(f, "Wide Orc", 501, sinf(50.0f * (gfloat)G_PI / 180.0f) * 1.4f, cosf(50.0f * (gfloat)G_PI / 180.0f) * 1.4f, TRUE);
	g_assert_null(lf_melee_find_target(lf_session_get_entities(f->session), NULL,
	                                   LF_ENTITY(lf_session_get_player(f->session)), f->eye, forward, NULL, NULL));

	/* --- classic: the swing finds nothing --- */
	lf_melee_toggle_ready(melee);
	tick = lf_melee_get_anim_time(50, LF_WEAPON_TYPE_MELEE, FALSE);
	g_assert_true(lf_melee_attack(melee, LF_SWING_DIRECTION_DOWN));
	lf_melee_update(melee, tick * 20.0f);
	g_assert_null(log.last);

	/* --- targeted: the update aims the swing at it --- */
	g_assert_true(lf_targeting_set_target(f->targeting, LF_TARGET_KIND_ENTITY, 501));
	lf_targeting_update(f->targeting, 0.016);
	g_assert_true(lf_melee_get_aim_target(melee) == LF_ENTITY(wide));
	for (i = 0; i < 3; i++) {
		g_assert_true(lf_melee_attack(melee, LF_SWING_DIRECTION_DOWN));
		lf_melee_update(melee, tick * 20.0f);
	}
	g_assert_true(log.last == LF_ENTITY(wide));

	/* --- spells: the view is turned to the target's middle --- */
	dir[0] = 0.0f;
	dir[1] = 0.0f;
	dir[2] = 1.0f;
	g_assert_true(lf_targeting_get_aim(f->targeting, f->eye, dir, (gfloat)LF_TARGETING_SPELL_RANGE));
	g_assert_cmpfloat(dir[0], >, 0.5f);
	/* out of range: along the view */
	dir[0] = 0.0f;
	dir[1] = 0.0f;
	dir[2] = 1.0f;
	g_assert_false(lf_targeting_get_aim(f->targeting, f->eye, dir, 0.5f));
	g_assert_cmpfloat(dir[2], ==, 1.0f);

	/* --- the cast unit (/cast [@focus]) wins over the target --- */
	add_foe(f, "Left Imp", 502, -3.0f, 3.0f, TRUE);
	lf_targeting_set_cast_unit(f->targeting, LF_TARGET_KIND_ENTITY, 502);
	g_assert_true(lf_targeting_get_aim(f->targeting, f->eye, dir, (gfloat)LF_TARGETING_SPELL_RANGE));
	g_assert_cmpfloat(dir[0], <, -0.5f);
	/* it runs out */
	lf_targeting_update(f->targeting, LF_TARGETING_CAST_UNIT_SECONDS + 0.1);
	g_assert_true(lf_targeting_get_aim(f->targeting, f->eye, dir, (gfloat)LF_TARGETING_SPELL_RANGE));
	g_assert_cmpfloat(dir[0], >, 0.5f);

	/* --- the option off: no aim, no preference --- */
	g_object_set(f->world.config, "combat-tab-targeting", FALSE, NULL);
	g_assert_false(lf_targeting_get_aim(f->targeting, f->eye, dir, (gfloat)LF_TARGETING_SPELL_RANGE));
	lf_targeting_update(f->targeting, 0.016);
	g_assert_null(lf_melee_get_aim_target(melee));
}

/* ------------------------------------------------------------------ */
/* macros and /assist                                                 */

/* a test source: a party member "Wren" (party1) who targets the foe 602,
 * and a person of another source */
static void
list_wren(
	LfTargeting *targeting,
	GPtrArray   *units,
	gpointer     user_data
){
	LfTargetUnit *unit;
	Fx *f;

	(void)targeting;
	f = (Fx *)user_data;
	unit = lf_target_unit_new(LF_TARGET_KIND_PEER, 9001);
	unit->realm_id = 9001;
	unit->name = g_strdup("Wren");
	unit->position[0] = f->eye[0] - 1.0f;
	unit->position[1] = f->eye[1] - 1.7f;
	unit->position[2] = f->eye[2] + 2.0f;
	unit->reaction = LF_TARGET_REACTION_FRIENDLY;
	unit->member = TRUE;
	unit->party_slot = 1;
	unit->health = 0.5f;
	unit->target_kind = LF_TARGET_KIND_ENTITY;
	unit->target_id = 602;
	g_ptr_array_add(units, unit);
}

static void
test_macros(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfTargetUnit) of = NULL;
	LfMacroRunner *runner;
	LfMacroUnitState unit;
	LfMacroState state;
	guint source;

	(void)data;
	runner = lf_macro_runner_get_for_session(f->session);
	add_foe(f, "Goblin", 601, 0.0f, 4.0f, TRUE);
	add_foe(f, "Shaman", 602, 2.0f, 6.0f, TRUE);
	source = lf_targeting_add_source(f->targeting, "test", list_wren, NULL, f, NULL);
	g_assert_cmpuint(source, >, 0);

	/* --- the commands exist --- */
	g_assert_true(lf_macro_runner_has_command(runner, "focus"));
	g_assert_true(lf_macro_runner_has_command(runner, "startattack"));
	g_assert_true(lf_macro_runner_has_command(runner, "assist"));
	g_assert_true(lf_macro_runner_has_command(runner, "targetlasttarget"));

	/* --- /targetenemy is Tab; /focus; the focus survives --- */
	g_assert_true(lf_macro_runner_execute(runner, "/targetenemy", &error));
	g_assert_no_error(error);
	g_assert_cmpuint(target_id(f), ==, 601);
	g_assert_true(lf_macro_runner_execute(runner, "/focus", &error));
	g_assert_true(lf_macro_runner_execute(runner, "/targetenemy", &error));
	g_assert_cmpuint(target_id(f), ==, 602);
	g_assert_true(lf_macro_runner_resolve_unit(runner, "focus", FALSE, &unit));
	g_assert_true(unit.exists);
	g_assert_true(unit.hostile);
	g_assert_true(lf_macro_runner_execute(runner, "/targetlasttarget", &error));
	g_assert_cmpuint(target_id(f), ==, 601);
	g_assert_true(lf_macro_runner_execute(runner, "/targetfocus", &error));
	g_assert_cmpuint(target_id(f), ==, 601);

	/* --- conditions: @focus, @party1, @mouseover, [harm] [help] --- */
	lf_macro_runner_get_state(runner, &state);
	g_assert_true(state.target_exists);
	g_assert_true(state.target_hostile);
	g_assert_true(lf_macro_runner_resolve_unit(runner, "party1", FALSE, &unit));
	g_assert_true(unit.member);
	g_assert_false(unit.hostile);
	g_assert_false(lf_macro_runner_resolve_unit(runner, "party2", FALSE, &unit));
	lf_targeting_update(f->targeting, 0.016);
	g_assert_true(lf_macro_runner_resolve_unit(runner, "mouseover", FALSE, &unit));
	g_assert_true(unit.hostile);
	/* a conditional line picks its alternative by the unit */
	{
		g_autoptr(LfMacroProgram) program = NULL;
		const gchar *chosen;
		const gchar *picked;

		program = lf_macro_program_parse("/focus [@party1,help] Wren-picked; [@focus,harm] Foe-picked\n", &error);
		g_assert_no_error(error);
		lf_macro_runner_get_state(runner, &state);
		chosen = lf_macro_program_select_unit(program, 0, &state,
		                                      (LfMacroUnitFunc)NULL, NULL, &picked);
		/* without a resolver named units do not exist: no alternative */
		g_assert_null(chosen);
	}
	/* through the runner: "[@party1,help]" holds, the focus becomes Wren */
	g_assert_true(lf_macro_runner_execute(runner, "/focus [@party1,help] party1; [@focus,harm]", &error));
	g_assert_no_error(error);
	{
		LfTargetKind kind;
		guint64 id;

		g_assert_true(lf_targeting_get_focus(f->targeting, &kind, &id));
		g_assert_cmpint(kind, ==, LF_TARGET_KIND_PEER);
		g_assert_cmpuint(id, ==, 9001);
	}
	g_assert_true(lf_macro_runner_execute(runner, "/clearfocus", &error));
	g_assert_false(lf_targeting_get_focus(f->targeting, NULL, NULL));
	/* /target [@party1]: the member's body */
	g_assert_true(lf_macro_runner_execute(runner, "/target [@party1]", &error));
	g_assert_no_error(error);
	g_assert_cmpuint(target_id(f), ==, 9001);
	lf_macro_runner_get_state(runner, &state);
	g_assert_true(state.target_exists);
	g_assert_true(state.target_member);
	g_assert_false(state.target_hostile);

	/* --- @targettarget, /assist: Wren targets the shaman --- */
	g_assert_true(lf_macro_runner_resolve_unit(runner, "targettarget", FALSE, &unit));
	g_assert_true(unit.hostile);
	of = lf_targeting_get_target_of_target(f->targeting);
	g_assert_nonnull(of);
	g_assert_cmpuint(of->id, ==, 602);
	g_assert_true(lf_macro_runner_execute(runner, "/assist", &error));
	g_assert_no_error(error);
	g_assert_cmpuint(target_id(f), ==, 602);
	/* by name, from any target: the multibox member's macro */
	g_assert_true(lf_macro_runner_execute(runner, "/targetenemy", &error));
	g_assert_true(lf_macro_runner_execute(runner, "/assist Wren", &error));
	g_assert_cmpuint(target_id(f), ==, 602);
	g_assert_true(lf_macro_runner_execute(runner, "/startattack", &error));
	g_assert_true(lf_targeting_is_attacking(f->targeting));
	g_assert_true(lf_macro_runner_execute(runner, "/stopattack", &error));
	g_assert_false(lf_targeting_is_attacking(f->targeting));
	/* someone with no target: /assist fails with the reason */
	g_assert_false(lf_macro_runner_execute(runner, "/assist Goblin", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);

	/* --- /startattack [@focus] targets the focus first --- */
	g_assert_true(lf_targeting_set_focus(f->targeting, LF_TARGET_KIND_ENTITY, 601));
	g_assert_true(lf_macro_runner_execute(runner, "/startattack [@focus]", &error));
	g_assert_no_error(error);
	g_assert_cmpuint(target_id(f), ==, 601);
	g_assert_true(lf_targeting_is_attacking(f->targeting));

	/* --- /cleartarget clears any kind (here a member) --- */
	g_assert_true(lf_macro_runner_execute(runner, "/target [@party1]", &error));
	g_assert_cmpuint(target_id(f), ==, 9001);
	g_assert_true(lf_macro_runner_execute(runner, "/cleartarget", &error));
	g_assert_cmpuint(target_id(f), ==, 0);

	/* --- /targetfriend: Wren --- */
	g_assert_true(lf_macro_runner_execute(runner, "/targetfriend", &error));
	g_assert_cmpuint(target_id(f), ==, 9001);

	/* --- the macro target set elsewhere (/target Name) is the target --- */
	g_assert_true(lf_macro_runner_execute(runner, "/target Shaman", &error));
	g_assert_cmpuint(target_id(f), ==, 602);

	g_assert_true(lf_targeting_remove_source(f->targeting, source));
	g_assert_false(lf_targeting_remove_source(f->targeting, source));
}

/* ------------------------------------------------------------------ */
/* the option's keys                                                  */

static gboolean
has_key(
	LfConfig    *config,
	const gchar *action,
	const gchar *key
){
	const gchar * const *keys;

	keys = lf_config_get_binding(config, action);
	return keys != NULL && g_strv_contains(keys, key);
}

static void
test_keys(
	Fx            *f,
	gconstpointer  data
){
	g_auto(GStrv) notes = NULL;
	LfConfig *config;
	const gchar *pad_jump[] = { "Space", "PadA", NULL };
	const gchar *mine[] = { "Grave", NULL };

	(void)data;
	config = f->world.config;

	/* --- on (the fixture turned it on): Tab, the right and side mouse
	 * buttons; the mode wheel moved to keypad 0 and says so --- */
	g_assert_true(has_key(config, "target-next", "Tab"));
	g_assert_true(has_key(config, "auto-attack", "MouseRight"));
	g_assert_true(has_key(config, "focus-target", "MouseSide"));
	g_assert_false(has_key(config, "interaction-wheel", "Tab"));
	g_assert_true(has_key(config, "interaction-wheel", "KP0"));
	notes = lf_targeting_get_key_notes(f->targeting);
	g_assert_true(g_strv_contains((const gchar * const *)notes, "interaction-wheel: Tab -> KP0"));
	/* no pad bound for the world: no pad keys */
	g_assert_false(has_key(config, "target-next", "PadRightStick"));

	/* --- off: everything back --- */
	g_object_set(config, "combat-tab-targeting", FALSE, NULL);
	g_assert_true(has_key(config, "interaction-wheel", "Tab"));
	g_assert_false(has_key(config, "interaction-wheel", "KP0"));
	g_assert_null(lf_config_get_binding(config, "target-next"));
	g_assert_null(lf_config_get_binding(config, "auto-attack"));

	/* --- the pad bound (the preset): the stick clicks; the camera moves --- */
	lf_config_set_binding(config, "jump", pad_jump);
	{
		const gchar *camera[] = { "F5", "PadRightStick", NULL };

		lf_config_set_binding(config, "toggle-camera", camera);
	}
	/* a key the player chose for target-next stays theirs */
	lf_config_set_binding(config, "target-next", mine);
	g_object_set(config, "combat-tab-targeting", TRUE, NULL);
	g_assert_false(has_key(config, "target-next", "Tab"));
	g_assert_true(has_key(config, "target-next", "Grave"));
	g_assert_true(has_key(config, "interaction-wheel", "Tab"));
	g_assert_true(has_key(config, "target-next", "PadRightStick"));
	g_assert_false(has_key(config, "toggle-camera", "PadRightStick"));
	g_assert_true(has_key(config, "toggle-camera", "PadRB+PadRightStick"));
	g_assert_true(has_key(config, "toggle-camera", "F5"));
	g_assert_true(has_key(config, "target-previous", "PadLB+PadRightStick"));
	g_assert_true(has_key(config, "auto-attack", "PadRB+PadLeftStick"));

	/* --- rebound meanwhile: the player's binding survives the off --- */
	{
		const gchar *other[] = { "MouseExtra", NULL };

		lf_config_set_binding(config, "auto-attack", other);
	}
	g_object_set(config, "combat-tab-targeting", FALSE, NULL);
	g_assert_true(has_key(config, "auto-attack", "MouseExtra"));
	g_assert_true(has_key(config, "toggle-camera", "PadRightStick"));
	g_assert_true(has_key(config, "target-next", "Grave"));
	g_assert_false(lf_targeting_apply_keys(f->targeting, FALSE));
}

/* the "Use controller" preset (U21.1), then the option: the stick clicks */
static void
test_pad_preset(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_auto(GStrv) camera = NULL;
	LfConfig *config;

	(void)data;
	config = f->world.config;
	g_object_set(config, "combat-tab-targeting", FALSE, NULL);
	g_assert_true(lf_controller_apply_preset(config, LF_CONTROLLER_FAMILY_DUALSENSE, FALSE, &error));
	g_assert_no_error(error);
	camera = lf_controller_preset_get_keys(LF_CONTROLLER_FAMILY_DUALSENSE, "toggle-camera");
	g_assert_nonnull(camera);
	g_assert_cmpstr(camera[0], ==, "PadRightStick");
	g_assert_true(has_key(config, "toggle-camera", "PadRightStick"));

	g_object_set(config, "combat-tab-targeting", TRUE, NULL);
	g_assert_true(has_key(config, "target-next", "Tab"));
	g_assert_true(has_key(config, "target-next", "PadRightStick"));
	g_assert_true(has_key(config, "toggle-camera", "PadRB+PadRightStick"));
	g_assert_true(has_key(config, "target-previous", "PadLB+PadRightStick"));
	g_assert_true(has_key(config, "auto-attack", "PadRB+PadLeftStick"));
	g_assert_true(has_key(config, "focus-target", "PadLB+PadLeftStick"));
	/* the chords are no preset chord's: nothing else holds them */
	g_assert_false(has_key(config, "action-bar-1-1", "PadRB+PadLeftStick"));

	g_object_set(config, "combat-tab-targeting", FALSE, NULL);
	g_assert_true(has_key(config, "toggle-camera", "PadRightStick"));
	g_assert_null(lf_config_get_binding(config, "target-previous"));
}

/* ------------------------------------------------------------------ */

int
main(
	int    argc,
	char **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/targeting/geometry", test_geometry);
	g_test_add("/targeting/tab-order", Fx, NULL, fx_setup, test_tab_order, fx_teardown);
	g_test_add("/targeting/click", Fx, NULL, fx_setup, test_click, fx_teardown);
	g_test_add("/targeting/focus", Fx, NULL, fx_setup, test_focus, fx_teardown);
	g_test_add("/targeting/auto-attack", Fx, NULL, fx_setup, test_auto_attack, fx_teardown);
	g_test_add("/targeting/aim", Fx, NULL, fx_setup, test_aim, fx_teardown);
	g_test_add("/targeting/macros", Fx, NULL, fx_setup, test_macros, fx_teardown);
	g_test_add("/targeting/keys", Fx, NULL, fx_setup, test_keys, fx_teardown);
	g_test_add("/targeting/pad-preset", Fx, NULL, fx_setup, test_pad_preset, fx_teardown);
	return g_test_run();
}
