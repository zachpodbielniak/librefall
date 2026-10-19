/*
 * test-tactics.c - M12 enemy tactics, telegraphs, poise, techniques
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * U12.2.  Hermetic: the built-in enemy table (numbers only), hand-built
 * collision rooms, the synthetic test session for the player's melee.
 * Covers the options' defaults, strike timing (a holder strikes, then
 * hops out of reach), strike tokens and the ring (allies aware of each
 * other), allies called on alert, cover selection against pillars and
 * props, props blocking sight and arrows, telegraph timing and dodging,
 * poise and stagger thresholds, weapon techniques' damage, reach,
 * sweep, stun and fatigue, and the per-tick cost of 40 foes.
 */

#include <librefall.h>
#include <glib/gstdio.h>
#include <math.h>
#include <string.h>

#include "combat/lf-combat-private.h"
#include "fixtures/lf-test-items.h"
#include "fixtures/lf-test-session.h"

/* DFU MobileTypes of the built-in table */
#define ID_RAT    (0)
#define ID_ORC    (7)
#define ID_GIANT  (16)
#define ID_GRIZZLY (4)
#define ID_ARCHER (141)

#define STEP (1.0f / 60.0f)

/* the per-tick budget of 40 foes with every M12 option on, in ms */
#define PERF_BUDGET_MS (4.0)

/* ------------------------------------------------------------------ */
/* Geometry                                                             */

static void
tri(
	LfCollisionGeometry *g,
	gfloat ax, gfloat ay, gfloat az,
	gfloat bx, gfloat by, gfloat bz,
	gfloat cx, gfloat cy, gfloat cz
){
	gfloat a[3];
	gfloat b[3];
	gfloat c[3];

	a[0] = ax; a[1] = ay; a[2] = az;
	b[0] = bx; b[1] = by; b[2] = bz;
	c[0] = cx; c[1] = cy; c[2] = cz;
	lf_collision_geometry_append_triangle(g, a, b, c, LF_COLLISION_TAG_STATIC);
}

/* an axis-aligned box of twelve triangles */
static void
box(
	LfCollisionGeometry *g,
	gfloat x0, gfloat y0, gfloat z0,
	gfloat x1, gfloat y1, gfloat z1
){
	tri(g, x0, y0, z0, x1, y0, z0, x1, y0, z1);
	tri(g, x0, y0, z0, x1, y0, z1, x0, y0, z1);
	tri(g, x0, y1, z0, x1, y1, z1, x1, y1, z0);
	tri(g, x0, y1, z0, x0, y1, z1, x1, y1, z1);
	tri(g, x0, y0, z0, x0, y1, z1, x0, y1, z0);
	tri(g, x0, y0, z0, x0, y0, z1, x0, y1, z1);
	tri(g, x1, y0, z0, x1, y1, z0, x1, y1, z1);
	tri(g, x1, y0, z0, x1, y1, z1, x1, y0, z1);
	tri(g, x0, y0, z0, x1, y1, z0, x1, y0, z0);
	tri(g, x0, y0, z0, x0, y1, z0, x1, y1, z0);
	tri(g, x0, y0, z1, x1, y0, z1, x1, y1, z1);
	tri(g, x0, y0, z1, x1, y1, z1, x0, y1, z1);
}

/* a closed room: floor top at y = 0, ceiling bottom at @height */
static void
room(
	LfCollisionGeometry *g,
	gfloat x0, gfloat z0,
	gfloat x1, gfloat z1,
	gfloat height
){
	box(g, x0, -1.0f, z0, x1, 0.0f, z1);
	box(g, x0, height, z0, x1, height + 1.0f, z1);
	box(g, x0 - 1.0f, 0.0f, z0, x0, height, z1);
	box(g, x1, 0.0f, z0, x1 + 1.0f, height, z1);
	box(g, x0, 0.0f, z0 - 1.0f, x1, height, z0);
	box(g, x0, 0.0f, z1, x1, height, z1 + 1.0f);
}

/* ------------------------------------------------------------------ */
/* The rig                                                              */

typedef struct {
	LfConfig            *config;
	LfHookBus           *hooks;
	LfRandom            *random;
	LfEnemyCatalog      *catalog;
	LfEntityManager     *manager;
	LfPlayer            *player;
	LfCollisionGeometry *geometry;
	LfCollisionWorld    *collision;
} Rig;

static void
rig_init(Rig *r)
{
	g_autoptr(GError) error = NULL;

	memset(r, 0, sizeof(*r));
	r->config = lf_config_new();
	r->hooks = lf_hook_bus_new();
	r->random = lf_random_new(1212);
	r->catalog = lf_enemy_catalog_new(lf_tables_get_default(), NULL, NULL, &error);
	g_assert_no_error(error);
	r->manager = lf_entity_manager_new(r->config, r->hooks, NULL, r->catalog, r->random);
	r->player = lf_player_new("Target", NULL);
	lf_entity_set_hook_bus(LF_ENTITY(r->player), r->hooks);
	lf_player_set_weapon_ready(r->player, TRUE);
	lf_entity_manager_set_player(r->manager, r->player);
	r->geometry = lf_collision_geometry_new();
}

static void
rig_finish(Rig *r)
{
	g_autoptr(GError) error = NULL;

	r->collision = lf_collision_world_new();
	g_assert_true(lf_collision_world_set_static(r->collision, r->geometry, &error));
	g_assert_no_error(error);
	lf_entity_manager_set_collision_world(r->manager, r->collision);
}

static void
rig_clear(Rig *r)
{
	g_clear_object(&r->manager);
	g_clear_object(&r->collision);
	g_clear_object(&r->geometry);
	g_clear_object(&r->player);
	g_clear_object(&r->catalog);
	g_clear_object(&r->random);
	g_clear_object(&r->hooks);
	g_clear_object(&r->config);
}

static void
rig_run(
	Rig    *r,
	gfloat  seconds
){
	guint frames;
	guint i;

	frames = (guint)(seconds / STEP);
	for (i = 0; i < frames; i++)
		lf_entity_manager_update(r->manager, STEP);
}

static void
place(
	LfEntity *entity,
	gfloat    x,
	gfloat    z
){
	gfloat feet[3];

	feet[0] = x;
	feet[1] = 0.0f;
	feet[2] = z;
	lf_entity_set_position(entity, feet);
}

static LfEnemy *
spawn(
	Rig    *r,
	gint    mobile_id,
	gfloat  x,
	gfloat  z
){
	g_autoptr(GError) error = NULL;
	LfEnemy *enemy;
	gfloat feet[3];

	feet[0] = x;
	feet[1] = 0.0f;
	feet[2] = z;
	enemy = lf_entity_manager_spawn_enemy(r->manager, mobile_id, feet, &error);
	g_assert_no_error(error);
	g_assert_nonnull(enemy);
	return enemy;
}

static gfloat
gap(
	LfEntity *a,
	LfEntity *b
){
	gfloat pa[3];
	gfloat pb[3];

	lf_entity_get_position(a, pa);
	lf_entity_get_position(b, pb);
	return sqrtf((pa[0] - pb[0]) * (pa[0] - pb[0]) + (pa[2] - pb[2]) * (pa[2] - pb[2]));
}

/* the player faces +Z, as every enemy spawns */
static void
face(
	LfEntity *entity,
	gfloat    yaw
){
	lf_entity_set_yaw(entity, yaw);
}

typedef struct {
	guint     attacks;
	guint     hits;
	guint     telegraphs;
	guint     windup_sounds;
	guint     arrow_hits;
	guint     shots;
	gdouble   last_telegraph;
	gdouble   last_attack;
	gdouble   clock;
	gfloat    windup;
} AiLog;

static void
on_attacked(
	LfEnemyAi *ai,
	LfEntity  *target,
	gint       damage,
	gboolean   hit,
	gpointer   user_data
){
	AiLog *log;

	(void)ai;
	(void)target;
	(void)damage;
	log = (AiLog *)user_data;
	log->attacks++;
	log->last_attack = log->clock;
	if (hit)
		log->hits++;
}

static void
on_telegraph(
	LfEnemyAi *ai,
	gfloat     seconds,
	gpointer   user_data
){
	AiLog *log;

	(void)ai;
	log = (AiLog *)user_data;
	log->telegraphs++;
	log->last_telegraph = log->clock;
	log->windup = seconds;
}

static void
on_sound(
	LfEnemyAi   *ai,
	const gchar *kind,
	gint         clip,
	gfloat       volume,
	gpointer     user_data
){
	AiLog *log;

	(void)ai;
	(void)clip;
	(void)volume;
	log = (AiLog *)user_data;
	if (g_strcmp0(kind, "windup") == 0)
		log->windup_sounds++;
	else if (g_strcmp0(kind, "arrow-hit") == 0)
		log->arrow_hits++;
	else if (g_strcmp0(kind, "arrow-shoot") == 0)
		log->shots++;
}

static void
watch(
	LfEnemy *enemy,
	AiLog   *log
){
	LfEnemyAi *ai;

	ai = lf_enemy_get_ai(enemy);
	g_signal_connect(ai, "attacked", G_CALLBACK(on_attacked), log);
	g_signal_connect(ai, "telegraph", G_CALLBACK(on_telegraph), log);
	g_signal_connect(ai, "sound", G_CALLBACK(on_sound), log);
}

/* ------------------------------------------------------------------ */
/* Options                                                              */

/* every M12 option is off by default: a plain run stays the base game */
static void
test_options_default(void)
{
	g_autoptr(LfConfig) config = NULL;
	Rig r;
	LfEnemy *orc;
	AiLog log;
	gboolean value;
	const gchar *names[] = { "ai-tactics", "ai-prop-cover", "combat-telegraphs", "combat-poise",
	                         "combat-techniques" };
	guint i;

	config = lf_config_new();
	for (i = 0; i < G_N_ELEMENTS(names); i++) {
		value = TRUE;
		g_object_get(config, names[i], &value, NULL);
		g_assert_false(value);
	}

	/* off: no tactic, no wind-up, the orc swings at once */
	rig_init(&r);
	room(r.geometry, -10.0f, -10.0f, 10.0f, 10.0f, 4.0f);
	rig_finish(&r);
	lf_player_set_god_mode(r.player, TRUE);
	place(LF_ENTITY(r.player), 0.0f, 3.0f);
	orc = spawn(&r, ID_ORC, 0.0f, 0.0f);
	memset(&log, 0, sizeof(log));
	watch(orc, &log);
	for (i = 0; i < 6 * 60; i++) {
		lf_entity_manager_update(r.manager, STEP);
		g_assert_cmpint(lf_enemy_ai_get_tactic(lf_enemy_get_ai(orc)), ==, LF_ENEMY_TACTIC_NONE);
		g_assert_false(lf_enemy_ai_is_winding_up(lf_enemy_get_ai(orc)));
	}
	g_assert_cmpuint(log.attacks, >=, 1);
	g_assert_cmpuint(log.telegraphs, ==, 0);
	g_assert_null(lf_poise_peek(LF_ENTITY(orc)));
	rig_clear(&r);
}

/* ------------------------------------------------------------------ */
/* Strike timing                                                        */

/*
 * A lone orc with tactics on takes a token, steps in and strikes; after
 * the blow it hops back out of reach (RECOVER) and comes back.
 */
static void
test_strike_timing(void)
{
	Rig r;
	LfEnemy *orc;
	LfEnemyAi *ai;
	AiLog log;
	gboolean recovered;
	gboolean back_in;
	gfloat farthest;
	guint i;

	rig_init(&r);
	g_object_set(r.config, "ai-tactics", TRUE, NULL);
	room(r.geometry, -15.0f, -15.0f, 15.0f, 15.0f, 4.0f);
	rig_finish(&r);
	lf_player_set_god_mode(r.player, TRUE);
	place(LF_ENTITY(r.player), 0.0f, 6.0f);
	face(LF_ENTITY(r.player), 180.0f);
	orc = spawn(&r, ID_ORC, 0.0f, 0.0f);
	ai = lf_enemy_get_ai(orc);
	memset(&log, 0, sizeof(log));
	watch(orc, &log);

	recovered = FALSE;
	back_in = FALSE;
	farthest = 0.0f;
	{
		gboolean engaged_again;
		guint attacks_then;

		engaged_again = FALSE;
		attacks_then = 0;
		for (i = 0; i < 20 * 60 && !back_in; i++) {
			lf_entity_manager_update(r.manager, STEP);
			log.clock += STEP;
			if (lf_enemy_ai_get_tactic(ai) == LF_ENEMY_TACTIC_RECOVER) {
				recovered = recovered || log.attacks > 0;
				farthest = MAX(farthest, gap(LF_ENTITY(orc), LF_ENTITY(r.player)));
			} else if (recovered && !engaged_again &&
			           lf_enemy_ai_get_tactic(ai) == LF_ENEMY_TACTIC_ENGAGE) {
				/* the hop is over: it holds a token again */
				engaged_again = TRUE;
				attacks_then = log.attacks;
				g_assert_true(lf_enemy_ai_has_strike_token(ai));
			}
			if (engaged_again && log.attacks > attacks_then)
				back_in = TRUE;
		}
	}
	g_assert_cmpuint(log.attacks, >=, 2);
	g_assert_true(recovered);
	/* it stepped back beyond its reach after the blow */
	g_assert_cmpfloat(farthest, >, LF_ENEMY_AI_MELEE_RANGE);
	g_assert_true(back_in);
	rig_clear(&r);
}

/* ------------------------------------------------------------------ */
/* The way through the navigator (M12 integration)                      */

/*
 * A grizzly bear (an animal: a coward) brought under a fifth of its
 * health flees straight away from the player, into a knee-high wall it
 * cannot step over (it still sees the player over it).  The flight's
 * goal lies past the wall, so the way goes through the space's navigator
 * (U12.1) round the wall's end instead of stopping at it: the bear ends
 * up behind the wall.  @mesh: the navigation mesh, else the walk grid.
 */
static void
navigator_flee_round_wall(gboolean mesh)
{
	g_autoptr(GError) error = NULL;
	g_autoptr(LfNavGrid) grid = NULL;
	g_autoptr(LfNavMesh) navmesh = NULL;
	Rig r;
	LfEnemy *bear;
	LfEnemyAi *ai;
	gboolean fled;
	gfloat feet[3];
	guint i;

	rig_init(&r);
	g_object_set(r.config, "ai-tactics", TRUE, NULL);
	room(r.geometry, -15.0f, -15.0f, 15.0f, 15.0f, 4.0f);
	box(r.geometry, -3.0f, 0.0f, -4.0f, 3.0f, 0.8f, -3.5f);
	rig_finish(&r);
	if (mesh) {
		navmesh = lf_nav_mesh_new();
		g_assert_true(lf_nav_mesh_bake(navmesh, r.geometry, r.collision, NULL, &error));
		g_assert_no_error(error);
		lf_nav_mesh_attach(navmesh, r.collision, NULL);
	} else {
		grid = lf_nav_grid_new();
		g_assert_true(lf_nav_grid_bake(grid, r.geometry, r.collision, NULL, &error));
		g_assert_no_error(error);
		lf_nav_grid_attach(grid, r.collision, NULL);
	}
	lf_player_set_god_mode(r.player, TRUE);
	place(LF_ENTITY(r.player), 0.0f, 1.0f);
	face(LF_ENTITY(r.player), 180.0f);
	bear = spawn(&r, ID_GRIZZLY, 0.0f, -2.0f);
	face(LF_ENTITY(bear), 0.0f);
	ai = lf_enemy_get_ai(bear);
	lf_enemy_ai_set_target(ai, LF_ENTITY(r.player));
	lf_entity_set_health(LF_ENTITY(bear), MAX(lf_entity_get_max_health(LF_ENTITY(bear)) / 10, 1));

	fled = FALSE;
	for (i = 0; i < 8 * 60; i++) {
		lf_entity_manager_update(r.manager, STEP);
		fled = fled || lf_enemy_ai_get_tactic(ai) == LF_ENEMY_TACTIC_FLEE;
	}
	g_assert_true(fled);
	lf_entity_get_position(LF_ENTITY(bear), feet);
	g_assert_cmpfloat(feet[1], <, 0.5f);
	/* behind the wall, not pressed against its near face */
	g_assert_cmpfloat(feet[2], <, -4.5f);
	rig_clear(&r);
}

static void
test_navigator_grid(void)
{
	navigator_flee_round_wall(FALSE);
}

static void
test_navigator_mesh(void)
{
	navigator_flee_round_wall(TRUE);
}

/* ------------------------------------------------------------------ */
/* Tokens and the ring                                                  */

/* the smallest angle between two foes around the player, in degrees */
static gfloat
min_angle(
	LfEntity  *centre,
	LfEnemy  **foes,
	guint      n,
	gboolean (*pick)(LfEnemy *)
){
	gfloat c[3];
	gfloat best;
	guint i;
	guint k;

	lf_entity_get_position(centre, c);
	best = 360.0f;
	for (i = 0; i < n; i++) {
		for (k = i + 1; k < n; k++) {
			gfloat a[3];
			gfloat b[3];
			gfloat d;

			if (!pick(foes[i]) || !pick(foes[k]))
				continue;
			lf_entity_get_position(LF_ENTITY(foes[i]), a);
			lf_entity_get_position(LF_ENTITY(foes[k]), b);
			d = fabsf(atan2f(a[0] - c[0], a[2] - c[2]) - atan2f(b[0] - c[0], b[2] - c[2])) *
			    180.0f / (gfloat)G_PI;
			if (d > 180.0f)
				d = 360.0f - d;
			best = MIN(best, d);
		}
	}
	return best;
}

static gboolean
on_ring(LfEnemy *enemy)
{
	return lf_enemy_ai_get_tactic(lf_enemy_get_ai(enemy)) == LF_ENEMY_TACTIC_RING;
}

/*
 * Five orcs on one player: never more than two strike tokens, the rest
 * wait on the ring outside reach, spread around the player (they do not
 * stand in each other's line), never swinging while they wait; tokens
 * are handed on, so every orc gets its turn.
 */
static void
test_tokens_and_ring(void)
{
	Rig r;
	LfEnemy *orcs[5];
	gboolean had_token[5];
	AiLog logs[5];
	gfloat spread;
	guint ring_checks;
	guint i;
	guint k;

	rig_init(&r);
	g_object_set(r.config, "ai-tactics", TRUE, NULL);
	room(r.geometry, -20.0f, -20.0f, 20.0f, 20.0f, 4.0f);
	rig_finish(&r);
	lf_player_set_god_mode(r.player, TRUE);
	place(LF_ENTITY(r.player), 0.0f, 0.0f);
	for (i = 0; i < G_N_ELEMENTS(orcs); i++) {
		gfloat angle;

		/* in a cluster in front of the player, all facing it */
		angle = ((gfloat)i - 2.0f) * 0.25f;
		orcs[i] = spawn(&r, ID_ORC, sinf(angle) * 8.0f, -cosf(angle) * 8.0f);
		face(LF_ENTITY(orcs[i]), 0.0f);
		memset(&logs[i], 0, sizeof(logs[i]));
		watch(orcs[i], &logs[i]);
		had_token[i] = FALSE;
	}

	spread = 360.0f;
	ring_checks = 0;
	for (k = 0; k < 30 * 60; k++) {
		guint holders;
		guint before[5];

		for (i = 0; i < G_N_ELEMENTS(orcs); i++)
			before[i] = logs[i].attacks;
		lf_entity_manager_update(r.manager, STEP);
		holders = 0;
		for (i = 0; i < G_N_ELEMENTS(orcs); i++) {
			LfEnemyAi *ai;

			ai = lf_enemy_get_ai(orcs[i]);
			if (lf_enemy_ai_has_strike_token(ai)) {
				holders++;
				had_token[i] = TRUE;
			}
			/* a waiting orc that has reached its slot stays outside reach
			 * and never starts a blow */
			if (lf_enemy_ai_get_tactic(ai) == LF_ENEMY_TACTIC_RING && k > 4 * 60) {
				g_assert_cmpfloat(gap(LF_ENTITY(orcs[i]), LF_ENTITY(r.player)), >,
				                  LF_ENEMY_AI_MELEE_RANGE * 0.8f);
				g_assert_cmpint(lf_mobile_billboard_get_state(lf_enemy_get_billboard(orcs[i])), !=,
				                LF_MOBILE_STATE_PRIMARY_ATTACK);
				(void)before;
			}
		}
		g_assert_cmpuint(holders, <=, 2);
		if (k > 6 * 60 && k % 60 == 0) {
			spread = MIN(spread, min_angle(LF_ENTITY(r.player), orcs, G_N_ELEMENTS(orcs), on_ring));
			ring_checks++;
		}
	}
	g_assert_cmpuint(ring_checks, >, 0);
	/* the waiters spread around the player: no two side by side */
	g_assert_cmpfloat(spread, >=, 20.0f);
	for (i = 0; i < G_N_ELEMENTS(orcs); i++) {
		g_assert_true(had_token[i]);
		g_assert_cmpuint(logs[i].attacks, >=, 1);
	}
	rig_clear(&r);
}

/* ------------------------------------------------------------------ */
/* Allies                                                               */

/*
 * An orc that sees the player calls the orc beside it whose view a
 * pillar blocks and that is too far to hear or sense the player;
 * without tactics the second orc never learns of the player.
 */
static void
run_alert(
	gboolean  tactics,
	gboolean *out_called
){
	Rig r;
	LfEnemy *seer;
	LfEnemy *blind;

	rig_init(&r);
	g_object_set(r.config, "ai-tactics", tactics, NULL);
	room(r.geometry, -15.0f, -15.0f, 15.0f, 40.0f, 4.0f);
	/* the pillar between the blind orc and the player */
	box(r.geometry, -1.0f, 0.0f, 4.0f, 1.0f, 4.0f, 6.0f);
	rig_finish(&r);
	lf_player_set_god_mode(r.player, TRUE);
	/* beyond the stealth check's and hearing's reach of the blind orc
	 * (25.6 and 25 m), in the seer's sight */
	place(LF_ENTITY(r.player), 0.0f, 30.0f);
	seer = spawn(&r, ID_ORC, 6.0f, 2.0f);
	blind = spawn(&r, ID_ORC, 0.0f, 2.0f);
	/* the player stands still and far: one update is enough for the seer */
	rig_run(&r, 0.2f);
	g_assert_nonnull(lf_enemy_ai_get_target(lf_enemy_get_ai(seer)));
	*out_called = lf_enemy_ai_get_target(lf_enemy_get_ai(blind)) == LF_ENTITY(r.player);
	rig_clear(&r);
}

static void
test_allies_alert(void)
{
	gboolean called;

	run_alert(FALSE, &called);
	g_assert_false(called);
	run_alert(TRUE, &called);
	g_assert_true(called);
}

/* ------------------------------------------------------------------ */
/* Cover                                                                */

/*
 * An archer next to a pillar, the player across the room: the cover is
 * behind the pillar (the player's eye cannot see it), within reach of
 * the archer, and its peek point sees the player; an empty room has no
 * cover; a prop is cover only with ai.prop-cover.
 */
static void
test_cover_selection(void)
{
	Rig r;
	LfEnemy *archer;
	LfEnemyAi *ai;
	gfloat threat_eye[3] = { 0.0f, 1.5f, 12.0f };
	gfloat cover[3];
	gfloat peek[3];
	gfloat direction[3];
	gfloat eye[3];
	gfloat length;
	gfloat feet[3];
	guint i;

	/* --- a pillar --- */
	rig_init(&r);
	room(r.geometry, -15.0f, -15.0f, 15.0f, 15.0f, 4.0f);
	box(r.geometry, -1.0f, 0.0f, -1.0f, 1.0f, 4.0f, 1.0f);
	rig_finish(&r);
	place(LF_ENTITY(r.player), 0.0f, 12.0f);
	archer = spawn(&r, ID_ARCHER, 2.5f, 0.0f);
	ai = lf_enemy_get_ai(archer);
	g_assert_true(lf_enemy_ai_find_cover(ai, r.manager, threat_eye, cover, peek));
	lf_entity_get_position(LF_ENTITY(archer), feet);
	g_assert_cmpfloat(sqrtf((cover[0] - feet[0]) * (cover[0] - feet[0]) +
	                        (cover[2] - feet[2]) * (cover[2] - feet[2])), <=, 4.6f);
	/* not on the player's side of the pillar */
	g_assert_cmpfloat(cover[2], <, 1.0f);
	memcpy(eye, cover, sizeof(eye));
	eye[1] += 1.2f;
	for (i = 0; i < 3; i++)
		direction[i] = eye[i] - threat_eye[i];
	length = sqrtf(direction[0] * direction[0] + direction[1] * direction[1] + direction[2] * direction[2]);
	for (i = 0; i < 3; i++)
		direction[i] /= length;
	g_assert_true(lf_collision_world_raycast(r.collision, threat_eye, direction, length, NULL));
	/* the peek point sees the player */
	memcpy(eye, peek, sizeof(eye));
	eye[1] += 1.2f;
	for (i = 0; i < 3; i++)
		direction[i] = eye[i] - threat_eye[i];
	length = sqrtf(direction[0] * direction[0] + direction[1] * direction[1] + direction[2] * direction[2]);
	for (i = 0; i < 3; i++)
		direction[i] /= length;
	g_assert_false(lf_collision_world_raycast(r.collision, threat_eye, direction, length, NULL));
	rig_clear(&r);

	/* --- an empty room: nowhere to hide --- */
	rig_init(&r);
	room(r.geometry, -15.0f, -15.0f, 15.0f, 15.0f, 4.0f);
	rig_finish(&r);
	archer = spawn(&r, ID_ARCHER, 2.5f, 0.0f);
	g_assert_false(lf_enemy_ai_find_cover(lf_enemy_get_ai(archer), r.manager, threat_eye, cover, peek));

	/* --- a large prop is cover only with the option --- */
	{
		gfloat base[3] = { 1.5f, 0.0f, 0.0f };

		g_assert_true(lf_prop_cover_add(lf_prop_cover_get_for(r.collision), 0, base, 0.8f, 3.0f));
	}
	g_assert_false(lf_enemy_ai_find_cover(lf_enemy_get_ai(archer), r.manager, threat_eye, cover, peek));
	g_object_set(r.config, "ai-prop-cover", TRUE, NULL);
	g_assert_true(lf_enemy_ai_find_cover(lf_enemy_get_ai(archer), r.manager, threat_eye, cover, peek));
	g_assert_cmpfloat(cover[2], <, 0.0f);
	rig_clear(&r);
}

/*
 * An archer with tactics on, a pillar beside it: between shots it goes
 * to its cover, then shoots again.
 */
static void
test_archer_uses_cover(void)
{
	Rig r;
	LfEnemy *archer;
	LfEnemyAi *ai;
	AiLog log;
	gboolean hid;
	guint i;

	rig_init(&r);
	g_object_set(r.config, "ai-tactics", TRUE, NULL);
	room(r.geometry, -15.0f, -15.0f, 15.0f, 15.0f, 4.0f);
	box(r.geometry, -1.0f, 0.0f, -1.0f, 1.0f, 4.0f, 1.0f);
	rig_finish(&r);
	lf_player_set_god_mode(r.player, TRUE);
	place(LF_ENTITY(r.player), 0.0f, 12.0f);
	face(LF_ENTITY(r.player), 180.0f);
	archer = spawn(&r, ID_ARCHER, 2.5f, 0.0f);
	ai = lf_enemy_get_ai(archer);
	memset(&log, 0, sizeof(log));
	watch(archer, &log);
	hid = FALSE;
	for (i = 0; i < 40 * 60 && !(hid && log.shots >= 2); i++) {
		lf_entity_manager_update(r.manager, STEP);
		if (lf_enemy_ai_get_tactic(ai) == LF_ENEMY_TACTIC_COVER && log.shots >= 1)
			hid = TRUE;
	}
	g_assert_true(lf_enemy_ai_get_cover(ai, NULL, NULL));
	g_assert_true(hid);
	g_assert_cmpuint(log.shots, >=, 2);
	rig_clear(&r);
}

/* ------------------------------------------------------------------ */
/* Props                                                                */

/* the index's own rules: two-way, groups, translation, clearing */
static void
test_prop_index(void)
{
	g_autoptr(LfCollisionWorld) collision = NULL;
	LfPropCover *cover;
	gfloat base[3] = { 0.0f, 0.0f, 5.0f };
	gfloat origin[3] = { 0.0f, 1.0f, 0.0f };
	gfloat forward[3] = { 0.0f, 0.0f, 1.0f };
	gfloat inside[3] = { 0.0f, 1.0f, 5.0f };
	gfloat over[3] = { 0.0f, 5.0f, 0.0f };
	gfloat shift[3] = { 10.0f, 0.0f, 0.0f };
	gfloat bad[3] = { NAN, 0.0f, 0.0f };
	gfloat distance;

	collision = lf_collision_world_new();
	g_assert_null(lf_prop_cover_peek(collision));
	cover = lf_prop_cover_get_for(collision);
	g_assert_true(lf_prop_cover_get_for(collision) == cover);

	/* degenerate cylinders are refused */
	g_assert_false(lf_prop_cover_add(cover, 0, base, 0.0f, 2.0f));
	g_assert_false(lf_prop_cover_add(cover, 0, bad, 1.0f, 2.0f));
	g_assert_false(lf_prop_cover_add(cover, 0, base, 1.0f, -1.0f));
	g_assert_cmpuint(lf_prop_cover_get_count(cover), ==, 0);

	g_assert_true(lf_prop_cover_add(cover, 7, base, 0.5f, 3.0f));
	g_assert_true(lf_prop_cover_raycast(cover, origin, forward, 10.0f, &distance));
	g_assert_cmpfloat_with_epsilon(distance, 4.5f, 1e-3f);
	/* too short, over the top, starting or ending inside: not blocked */
	g_assert_false(lf_prop_cover_raycast(cover, origin, forward, 4.0f, NULL));
	g_assert_false(lf_prop_cover_raycast(cover, over, forward, 10.0f, NULL));
	g_assert_false(lf_prop_cover_raycast(cover, inside, forward, 10.0f, NULL));
	g_assert_false(lf_prop_cover_raycast(cover, origin, forward, 5.0f, NULL));
	/* a missile's step that ends inside has entered it; one starting
	 * inside (loosed beside the trunk) flies */
	g_assert_true(lf_prop_cover_sweep_missile(cover, origin, forward, 5.0f, &distance));
	g_assert_cmpfloat_with_epsilon(distance, 4.5f, 1e-3f);
	g_assert_false(lf_prop_cover_sweep_missile(cover, inside, forward, 10.0f, NULL));

	/* the option gates the shared question */
	{
		g_autoptr(LfConfig) config = lf_config_new();

		g_assert_false(lf_prop_cover_blocks(config, collision, origin, forward, 10.0f, NULL));
		g_object_set(config, "ai-prop-cover", TRUE, NULL);
		g_assert_true(lf_prop_cover_blocks(config, collision, origin, forward, 10.0f, NULL));
		g_assert_false(lf_prop_cover_blocks(NULL, collision, origin, forward, 10.0f, NULL));
	}

	/* a floating origin shift moves it with the world */
	lf_collision_world_translate(collision, shift);
	g_assert_false(lf_prop_cover_raycast(cover, origin, forward, 10.0f, NULL));
	origin[0] = 10.0f;
	g_assert_true(lf_prop_cover_raycast(cover, origin, forward, 10.0f, NULL));

	/* groups leave with their pixel; clearing the world clears it */
	lf_prop_cover_remove_group(cover, 3);
	g_assert_cmpuint(lf_prop_cover_get_count(cover), ==, 1);
	lf_prop_cover_remove_group(cover, 7);
	g_assert_cmpuint(lf_prop_cover_get_count(cover), ==, 0);
	g_assert_true(lf_prop_cover_add(cover, 0, base, 0.5f, 3.0f));
	lf_collision_world_clear(collision);
	g_assert_cmpuint(lf_prop_cover_get_count(cover), ==, 0);

	/* which flats are cover */
	g_assert_true(lf_prop_cover_is_cover_flat(500, 1.0f, 3.0f));
	g_assert_false(lf_prop_cover_is_cover_flat(500, 0.3f, 3.0f));
	g_assert_false(lf_prop_cover_is_cover_flat(500, 1.0f, 0.8f));
	g_assert_false(lf_prop_cover_is_cover_flat(210, 1.0f, 3.0f));
	g_assert_false(lf_prop_cover_is_cover_flat(199, 1.0f, 3.0f));
}

/* many props along a long ray: the grid finds the nearest */
static void
test_prop_grid(void)
{
	g_autoptr(LfCollisionWorld) collision = NULL;
	LfPropCover *cover;
	gfloat origin[3] = { -0.3f, 1.0f, -50.0f };
	gfloat direction[3];
	gfloat distance;
	guint i;

	collision = lf_collision_world_new();
	cover = lf_prop_cover_get_for(collision);
	for (i = 0; i < 2000; i++) {
		gfloat base[3];

		base[0] = (gfloat)(i % 50) * 7.0f + 20.0f;
		base[1] = 0.0f;
		base[2] = (gfloat)(i / 50) * 7.0f;
		g_assert_true(lf_prop_cover_add(cover, 1, base, 0.6f, 4.0f));
	}
	{
		gfloat base[3] = { 0.0f, 0.0f, 40.0f };

		g_assert_true(lf_prop_cover_add(cover, 1, base, 1.0f, 4.0f));
	}
	direction[0] = 0.0f;
	direction[1] = 0.0f;
	direction[2] = 1.0f;
	g_assert_true(lf_prop_cover_raycast(cover, origin, direction, 200.0f, &distance));
	g_assert_cmpfloat(distance, >, 88.0f);
	g_assert_cmpfloat(distance, <, 89.1f);
	/* diagonally through the field (x = z + 20 meets the first trunk at
	 * (20, 0)), and along a lane between the rows nothing is met */
	direction[0] = 0.7071f;
	direction[2] = 0.7071f;
	origin[0] = 10.0f;
	origin[2] = -10.0f;
	g_assert_true(lf_prop_cover_raycast(cover, origin, direction, 400.0f, &distance));
	g_assert_cmpfloat_with_epsilon(distance, 14.142f - 0.6f, 0.05f);
	direction[0] = 1.0f;
	direction[2] = 0.0f;
	origin[0] = 0.0f;
	origin[2] = 3.5f;
	g_assert_false(lf_prop_cover_raycast(cover, origin, direction, 400.0f, NULL));
}

/*
 * A large prop between an orc and the player hides the player with
 * ai.prop-cover, and stops an archer's arrow already in flight.
 */
static void
test_prop_blocks_sight_and_arrows(void)
{
	Rig r;
	LfEnemy *orc;
	LfEnemy *archer;
	AiLog log;
	gfloat base[3] = { 0.0f, 0.0f, 3.0f };
	guint attacks;
	guint i;

	rig_init(&r);
	room(r.geometry, -15.0f, -30.0f, 15.0f, 30.0f, 6.0f);
	rig_finish(&r);
	place(LF_ENTITY(r.player), 0.0f, 8.0f);
	orc = spawn(&r, ID_ORC, 0.0f, 0.0f);
	g_assert_true(lf_prop_cover_add(lf_prop_cover_get_for(r.collision), 0, base, 0.8f, 4.0f));
	g_assert_true(lf_enemy_ai_can_see(lf_enemy_get_ai(orc), r.manager, LF_ENTITY(r.player)));
	g_object_set(r.config, "ai-prop-cover", TRUE, NULL);
	g_assert_false(lf_enemy_ai_can_see(lf_enemy_get_ai(orc), r.manager, LF_ENTITY(r.player)));
	lf_entity_die(LF_ENTITY(orc), NULL);
	rig_clear(&r);

	/* --- the arrow --- */
	rig_init(&r);
	room(r.geometry, -15.0f, -30.0f, 15.0f, 30.0f, 6.0f);
	rig_finish(&r);
	lf_player_set_god_mode(r.player, TRUE);
	place(LF_ENTITY(r.player), 0.0f, 20.0f);
	archer = spawn(&r, ID_ARCHER, 0.0f, -20.0f);
	memset(&log, 0, sizeof(log));
	watch(archer, &log);
	g_object_set(r.config, "ai-prop-cover", TRUE, NULL);
	for (i = 0; i < 30 * 60 && lf_enemy_ai_get_arrow_count(lf_enemy_get_ai(archer)) == 0; i++)
		lf_entity_manager_update(r.manager, STEP);
	g_assert_cmpuint(lf_enemy_ai_get_arrow_count(lf_enemy_get_ai(archer)), >, 0);
	attacks = log.attacks;
	{
		gfloat at[3];
		gfloat prop[3];

		/* a trunk across the arrow's way, ahead of it */
		g_assert_true(lf_enemy_ai_get_arrow_position(lf_enemy_get_ai(archer), 0, at));
		prop[0] = at[0];
		prop[1] = 0.0f;
		prop[2] = MIN(at[2] + 6.0f, 15.0f);
		g_assert_true(lf_prop_cover_add(lf_prop_cover_get_for(r.collision), 0, prop, 1.0f, 6.0f));
	}
	for (i = 0; i < 60 && lf_enemy_ai_get_arrow_count(lf_enemy_get_ai(archer)) > 0; i++)
		lf_entity_manager_update(r.manager, STEP);
	g_assert_cmpuint(lf_enemy_ai_get_arrow_count(lf_enemy_get_ai(archer)), ==, 0);
	g_assert_cmpuint(log.attacks, ==, attacks);
	g_assert_cmpuint(log.arrow_hits, >=, 1);
	rig_clear(&r);
}

/* ------------------------------------------------------------------ */
/* G9: spells wear poise, foe techniques                                */

static void
test_poise_spells(void)
{
	Rig r;
	LfEnemy *orc;
	LfPoise *poise;
	gfloat before;

	rig_init(&r);
	room(r.geometry, -10.0f, -10.0f, 10.0f, 10.0f, 12.0f);
	rig_finish(&r);
	place(LF_ENTITY(r.player), 0.0f, 9.0f);
	orc = spawn(&r, ID_ORC, 0.0f, -5.0f);
	poise = lf_poise_get_for(LF_ENTITY(orc));
	before = lf_poise_get_value(poise);

	/* no damage, nothing; a bolt wears a share of its damage */
	g_assert_false(lf_poise_apply_spell(LF_ENTITY(orc), 0));
	g_assert_cmpfloat(lf_poise_get_value(poise), ==, before);
	g_assert_false(lf_poise_apply_spell(LF_ENTITY(orc), 5));
	g_assert_cmpfloat_with_epsilon(lf_poise_get_value(poise), before - 5.0f * LF_POISE_SPELL_WEIGHT, 1e-4f);

	/* enough of them stagger it */
	{
		guint i;
		gboolean staggered;

		staggered = FALSE;
		for (i = 0; i < 50 && !staggered; i++)
			staggered = lf_poise_apply_spell(LF_ENTITY(orc), 30);
		g_assert_true(staggered);
		g_assert_true(lf_poise_is_staggered(poise));
	}
	/* the dead are not worn */
	lf_entity_die(LF_ENTITY(orc), LF_ENTITY(r.player));
	g_assert_false(lf_poise_apply_spell(LF_ENTITY(orc), 30));
	rig_clear(&r);
}

typedef struct {
	guint  techniques;
	gint   last;
	guint  telegraphs;
	gfloat longest;
} TechLog;

static void
on_tech_telegraph(
	LfEnemyAi *ai,
	gfloat     seconds,
	gpointer   user_data
){
	TechLog *log;

	(void)ai;
	log = (TechLog *)user_data;
	log->telegraphs++;
	log->longest = MAX(log->longest, seconds);
}

static void
on_tech_technique(
	LfEnemyAi *ai,
	gint       technique,
	gpointer   user_data
){
	TechLog *log;

	(void)ai;
	log = (TechLog *)user_data;
	log->techniques++;
	log->last = technique;
}

/* runs an armed orc against a god mode player and reports its blows */
static void
run_armed_orc(
	gboolean  enemy_techniques,
	TechLog  *log
){
	g_autoptr(LfItemTemplateTable) table = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(LfItem) sword = NULL;
	Rig r;
	LfEnemy *orc;
	guint i;

	rig_init(&r);
	g_object_set(r.config, "combat-telegraphs", TRUE, "combat-enemy-techniques", enemy_techniques, NULL);
	room(r.geometry, -10.0f, -10.0f, 10.0f, 10.0f, 4.0f);
	rig_finish(&r);
	lf_player_set_god_mode(r.player, TRUE);
	place(LF_ENTITY(r.player), 0.0f, 1.8f);
	orc = spawn(&r, ID_ORC, 0.0f, 0.0f);
	table = lf_ti_template_table();
	sword = lf_item_new_weapon(table, 7, 0, &error);
	g_assert_no_error(error);
	lf_item_collection_add(lf_entity_get_items(LF_ENTITY(orc)), sword);
	g_assert_cmpint(lf_equip_table_equip(lf_entity_get_equipment(LF_ENTITY(orc)), sword, NULL), !=,
	                LF_EQUIP_SLOT_NONE);
	memset(log, 0, sizeof(*log));
	g_signal_connect(lf_enemy_get_ai(orc), "telegraph", G_CALLBACK(on_tech_telegraph), log);
	g_signal_connect(lf_enemy_get_ai(orc), "technique", G_CALLBACK(on_tech_technique), log);
	for (i = 0; i < 90 * 60 && log->telegraphs < 40; i++)
		lf_entity_manager_update(r.manager, STEP);
	rig_clear(&r);
}

static void
test_enemy_techniques(void)
{
	TechLog off;
	TechLog on;

	/* off: wind-ups stay within the plain bounds, no technique */
	run_armed_orc(FALSE, &off);
	g_assert_cmpuint(off.telegraphs, >=, 10);
	g_assert_cmpuint(off.techniques, ==, 0);
	g_assert_cmpfloat(off.longest, <=, LF_ENEMY_AI_WINDUP_MAX + 1e-4f);

	/* on: about a quarter of the blows carry one, with the longer tell */
	run_armed_orc(TRUE, &on);
	g_assert_cmpuint(on.telegraphs, >=, 10);
	g_assert_cmpuint(on.techniques, >=, 1);
	g_assert_cmpuint(on.techniques, <, on.telegraphs);
	g_assert_cmpint(on.last, !=, LF_WEAPON_TECHNIQUE_NONE);
	g_assert_cmpfloat(on.longest, >, LF_ENEMY_AI_WINDUP_MAX);
	g_assert_cmpfloat(on.longest, <=, LF_ENEMY_AI_WINDUP_MAX * LF_ENEMY_AI_TECHNIQUE_WINDUP + 1e-4f);
}

/* ------------------------------------------------------------------ */
/* Telegraphs                                                           */

/*
 * With combat.telegraphs an orc in reach winds up for 0.6 .. 0.9 s (the
 * signal, the wind-up sound, the tell rising on its sprite) before its
 * swing; the blow is judged at the swing's hit frame, after the wind-up.
 */
static void
test_telegraph_timing(void)
{
	Rig r;
	LfEnemy *orc;
	LfEnemyAi *ai;
	AiLog log;
	gfloat peak;
	gboolean released;
	guint i;

	rig_init(&r);
	g_object_set(r.config, "combat-telegraphs", TRUE, NULL);
	room(r.geometry, -10.0f, -10.0f, 10.0f, 10.0f, 4.0f);
	rig_finish(&r);
	lf_player_set_god_mode(r.player, TRUE);
	place(LF_ENTITY(r.player), 0.0f, 1.8f);
	orc = spawn(&r, ID_ORC, 0.0f, 0.0f);
	ai = lf_enemy_get_ai(orc);
	memset(&log, 0, sizeof(log));
	watch(orc, &log);
	peak = 0.0f;
	released = FALSE;
	for (i = 0; i < 20 * 60 && log.attacks < 3; i++) {
		guint telegraphs;
		guint attacks;

		telegraphs = log.telegraphs;
		attacks = log.attacks;
		lf_entity_manager_update(r.manager, STEP);
		log.clock += STEP;
		if (lf_enemy_ai_is_winding_up(ai)) {
			peak = MAX(peak, lf_mobile_billboard_get_tell(lf_enemy_get_billboard(orc)));
			g_assert_cmpfloat(lf_enemy_ai_get_windup_remaining(ai), <=, LF_ENEMY_AI_WINDUP_MAX);
		}
		if (log.telegraphs > telegraphs) {
			g_assert_cmpfloat(log.windup, >=, LF_ENEMY_AI_WINDUP_MIN);
			g_assert_cmpfloat(log.windup, <=, LF_ENEMY_AI_WINDUP_MAX);
		}
		/* every judged blow comes a wind-up after its telegraph */
		if (log.attacks > attacks && log.telegraphs > 0) {
			g_assert_cmpfloat(log.last_attack - log.last_telegraph, >=, LF_ENEMY_AI_WINDUP_MIN - STEP);
			released = TRUE;
		}
	}
	g_assert_cmpuint(log.telegraphs, >=, 3);
	g_assert_cmpuint(log.windup_sounds, >=, log.telegraphs);
	g_assert_true(released);
	g_assert_cmpfloat_with_epsilon(peak, 1.0f, 1e-4f);
	/* no tell once the wind-up is over */
	if (!lf_enemy_ai_is_winding_up(ai))
		g_assert_cmpfloat(lf_mobile_billboard_get_tell(lf_enemy_get_billboard(orc)), ==, 0.0f);
	rig_clear(&r);
}

/*
 * The player backs out of reach (or steps aside once the wind-up locked)
 * every time a blow is telegraphed: no blow lands.  Standing still the
 * same orc lands blows.
 */
static guint
run_dodge(
	gboolean dodge,
	gboolean sideways
){
	Rig r;
	LfEnemy *orc;
	LfEnemyAi *ai;
	AiLog log;
	guint i;
	guint hits;

	rig_init(&r);
	g_object_set(r.config, "combat-telegraphs", TRUE, NULL);
	room(r.geometry, -20.0f, -20.0f, 20.0f, 20.0f, 4.0f);
	rig_finish(&r);
	lf_player_set_god_mode(r.player, TRUE);
	place(LF_ENTITY(r.player), 0.0f, 1.8f);
	orc = spawn(&r, ID_ORC, 0.0f, 0.0f);
	ai = lf_enemy_get_ai(orc);
	memset(&log, 0, sizeof(log));
	watch(orc, &log);
	for (i = 0; i < 30 * 60 && log.attacks < 6; i++) {
		lf_entity_manager_update(r.manager, STEP);
		if (dodge && lf_enemy_ai_is_winding_up(ai)) {
			gfloat orc_feet[3];
			gfloat feet[3];
			gfloat dx;
			gfloat dz;
			gfloat length;

			/* past half the wind-up: the orc's aim is locked */
			if (sideways && lf_enemy_ai_get_windup_remaining(ai) > 0.25f)
				continue;
			lf_entity_get_position(LF_ENTITY(orc), orc_feet);
			lf_entity_get_position(LF_ENTITY(r.player), feet);
			dx = feet[0] - orc_feet[0];
			dz = feet[2] - orc_feet[2];
			length = MAX(sqrtf(dx * dx + dz * dz), 1e-3f);
			if (sideways) {
				/* two metres to the side */
				feet[0] = orc_feet[0] + dx / length * 1.8f - dz / length * 2.0f;
				feet[2] = orc_feet[2] + dz / length * 1.8f + dx / length * 2.0f;
			} else {
				/* a step and a half out of reach */
				feet[0] = orc_feet[0] + dx / length * 4.0f;
				feet[2] = orc_feet[2] + dz / length * 4.0f;
			}
			feet[1] = 0.0f;
			lf_entity_set_position(LF_ENTITY(r.player), feet);
		}
	}
	g_assert_cmpuint(log.attacks, >=, 3);
	hits = log.hits;
	rig_clear(&r);
	return hits;
}

static void
test_telegraph_dodge(void)
{
	g_assert_cmpuint(run_dodge(FALSE, FALSE), >, 0);
	g_assert_cmpuint(run_dodge(TRUE, FALSE), ==, 0);
	g_assert_cmpuint(run_dodge(TRUE, TRUE), ==, 0);
}

/* a foe winding up holds through a blow: no knock-back */
static void
test_telegraph_holds_knockback(void)
{
	Rig r;
	LfEnemy *orc;
	LfEnemyAi *ai;
	gfloat push[3] = { 0.0f, 0.0f, -1.0f };
	guint i;

	rig_init(&r);
	g_object_set(r.config, "combat-telegraphs", TRUE, NULL);
	room(r.geometry, -10.0f, -10.0f, 10.0f, 10.0f, 4.0f);
	rig_finish(&r);
	lf_player_set_god_mode(r.player, TRUE);
	place(LF_ENTITY(r.player), 0.0f, 1.8f);
	orc = spawn(&r, ID_ORC, 0.0f, 0.0f);
	ai = lf_enemy_get_ai(orc);
	for (i = 0; i < 20 * 60 && !lf_enemy_ai_is_winding_up(ai); i++)
		lf_entity_manager_update(r.manager, STEP);
	g_assert_true(lf_enemy_ai_is_winding_up(ai));
	g_assert_cmpfloat(lf_enemy_ai_apply_hit_knockback(ai, LF_ENTITY(r.player), 20, push), ==, 0.0f);
	rig_clear(&r);
}

/* ------------------------------------------------------------------ */
/* Poise                                                                */

static void
test_poise_thresholds(void)
{
	Rig r;
	LfEnemy *rat;
	LfEnemy *giant;
	LfPoise *poise;
	LfPoise *player_poise;
	guint staggers;
	gfloat max;

	rig_init(&r);
	room(r.geometry, -10.0f, -10.0f, 10.0f, 10.0f, 12.0f);
	rig_finish(&r);
	place(LF_ENTITY(r.player), 0.0f, 9.0f);
	rat = spawn(&r, ID_RAT, -5.0f, -5.0f);
	giant = spawn(&r, ID_GIANT, 5.0f, -5.0f);

	/* --- the meters by weight class --- */
	poise = lf_poise_get_for(LF_ENTITY(rat));
	g_assert_true(lf_poise_get_for(LF_ENTITY(rat)) == poise);
	g_assert_cmpfloat(lf_poise_get_max(poise), >=, 6.0f);
	g_assert_cmpfloat(lf_poise_get_value(poise), ==, lf_poise_get_max(poise));
	g_assert_cmpfloat(lf_poise_get_max(lf_poise_get_for(LF_ENTITY(giant))), >=, 60.0f);
	g_assert_cmpfloat(lf_poise_get_stagger_seconds(lf_poise_get_for(LF_ENTITY(giant))), <,
	                  lf_poise_get_stagger_seconds(poise));
	player_poise = lf_poise_get_for(LF_ENTITY(r.player));
	g_assert_cmpfloat_with_epsilon(lf_poise_get_max(player_poise),
		15.0f + 0.25f * (gfloat)lf_entity_get_attribute(LF_ENTITY(r.player), LF_ATTRIBUTE_ENDURANCE) +
		0.15f * (gfloat)lf_entity_get_attribute(LF_ENTITY(r.player), LF_ATTRIBUTE_STRENGTH), 1e-3f);
	g_assert_cmpfloat(lf_poise_get_stagger_seconds(player_poise), ==, LF_POISE_PLAYER_STAGGER);

	/* --- wear: nothing below the meter, a stagger at zero --- */
	max = lf_poise_get_max(poise);
	staggers = 0;
	g_assert_false(lf_poise_wear(poise, -5.0f));
	g_assert_false(lf_poise_wear(poise, NAN));
	g_assert_false(lf_poise_wear(poise, max * 0.6f));
	g_assert_cmpfloat_with_epsilon(lf_poise_get_value(poise), max * 0.4f, 1e-3f);
	g_assert_false(lf_poise_is_staggered(poise));
	if (lf_poise_wear(poise, max * 0.5f))
		staggers++;
	g_assert_cmpuint(staggers, ==, 1);
	g_assert_true(lf_poise_is_staggered(poise));
	g_assert_cmpfloat(lf_poise_get_stagger_remaining(poise), ==, lf_poise_get_stagger_seconds(poise));
	g_assert_cmpfloat(lf_poise_damage_scale(LF_ENTITY(rat)), ==, LF_POISE_STAGGER_TAKEN);
	g_assert_true(lf_enemy_ai_is_staggered(lf_enemy_get_ai(rat)) == FALSE);

	/* the staggered rat does nothing; the AI reports it */
	rig_run(&r, 0.1f);
	g_assert_true(lf_enemy_ai_is_staggered(lf_enemy_get_ai(rat)));
	g_assert_cmpint(lf_enemy_ai_get_tactic(lf_enemy_get_ai(rat)), ==, LF_ENEMY_TACTIC_STAGGERED);

	/* --- no stagger while staggered or immune --- */
	g_assert_false(lf_poise_wear(poise, max * 2.0f));
	g_assert_false(lf_poise_stagger(poise, 1.0f));
	lf_poise_update(poise, lf_poise_get_stagger_seconds(poise) + 0.01f);
	g_assert_false(lf_poise_is_staggered(poise));
	g_assert_true(lf_poise_is_immune(poise));
	g_assert_false(lf_poise_wear(poise, max * 2.0f));
	lf_poise_update(poise, LF_POISE_STAGGER_IMMUNE + 0.01f);
	g_assert_false(lf_poise_is_immune(poise));

	/* --- regeneration after the delay --- */
	g_assert_false(lf_poise_wear(poise, max * 0.5f));
	lf_poise_update(poise, LF_POISE_REGEN_DELAY * 0.5f);
	g_assert_cmpfloat_with_epsilon(lf_poise_get_value(poise), max * 0.5f, 1e-3f);
	lf_poise_update(poise, LF_POISE_REGEN_DELAY);
	lf_poise_update(poise, 0.5f);
	g_assert_cmpfloat(lf_poise_get_value(poise), >, max * 0.5f);
	lf_poise_update(poise, 1.0f / LF_POISE_REGEN_RATE + 0.1f);
	g_assert_cmpfloat(lf_poise_get_value(poise), ==, max);

	/* --- a forced stagger (a stun bash), reset --- */
	g_assert_true(lf_poise_stagger(poise, 0.3f));
	g_assert_cmpfloat(lf_poise_get_stagger_remaining(poise), ==, 0.3f);
	lf_poise_reset(poise);
	g_assert_false(lf_poise_is_immune(poise));

	/* --- the dead never stagger --- */
	lf_entity_die(LF_ENTITY(rat), NULL);
	g_assert_false(lf_poise_stagger(poise, 1.0f));
	g_assert_false(lf_poise_apply_blow(LF_ENTITY(rat), LF_ENTITY(r.player), NULL, 50, FALSE, 1.0f));
	g_assert_false(lf_poise_entity_is_staggered(LF_ENTITY(r.player)));
	rig_clear(&r);
}

/* heavy weapons weigh more on the meter */
static void
test_poise_blow_weights(void)
{
	g_autoptr(LfItemTemplateTable) table = NULL;
	g_autoptr(LfItem) dagger = NULL;
	g_autoptr(LfItem) longsword = NULL;
	g_autoptr(LfItem) claymore = NULL;
	g_autoptr(LfItem) mace = NULL;
	g_autoptr(LfItem) axe = NULL;
	g_autoptr(LfPlayer) player = NULL;
	g_autoptr(GError) error = NULL;

	table = lf_ti_template_table();
	dagger = lf_item_new_weapon(table, 113 - 113, 0, &error);
	g_assert_no_error(error);
	longsword = lf_item_new_weapon(table, 120 - 113, 0, &error);
	g_assert_no_error(error);
	claymore = lf_item_new_weapon(table, 122 - 113, 0, &error);
	g_assert_no_error(error);
	mace = lf_item_new_weapon(table, 124 - 113, 0, &error);
	g_assert_no_error(error);
	axe = lf_item_new_weapon(table, 128 - 113, 0, &error);
	g_assert_no_error(error);
	player = lf_player_new("Striker", NULL);

	g_assert_cmpint(lf_item_template_table_get_skill(table, 124), ==, LF_SKILL_BLUNT_WEAPON);
	g_assert_cmpfloat(lf_poise_blow_weight(LF_ENTITY(player), mace, FALSE), ==, 1.5f);
	g_assert_cmpfloat(lf_poise_blow_weight(LF_ENTITY(player), longsword, FALSE), ==, 1.0f);
	g_assert_cmpfloat(lf_poise_blow_weight(LF_ENTITY(player), dagger, FALSE), ==, 0.7f);
	g_assert_cmpfloat(lf_poise_blow_weight(LF_ENTITY(player), NULL, FALSE), ==, 0.6f);
	g_assert_cmpfloat(lf_poise_blow_weight(LF_ENTITY(player), NULL, TRUE), ==, 0.5f);
	g_assert_cmpfloat(lf_poise_blow_weight(LF_ENTITY(player), axe, FALSE), >=, 1.25f);
	/* a two-handed blade weighs more than a one-handed one */
	g_assert_cmpfloat(lf_poise_blow_weight(LF_ENTITY(player), claymore, FALSE), >,
	                  lf_poise_blow_weight(LF_ENTITY(player), longsword, FALSE));
	g_assert_cmpfloat(lf_poise_blow_weight(LF_ENTITY(player), mace, FALSE), >,
	                  lf_poise_blow_weight(LF_ENTITY(player), dagger, FALSE));
}

/* with combat.poise the orcs' blows wear the player's meter and stagger it */
static void
test_poise_player_staggers(void)
{
	Rig r;
	LfEnemy *orc;
	gboolean staggered;
	guint i;

	rig_init(&r);
	g_object_set(r.config, "combat-poise", TRUE, NULL);
	room(r.geometry, -10.0f, -10.0f, 10.0f, 10.0f, 4.0f);
	rig_finish(&r);
	place(LF_ENTITY(r.player), 0.0f, 1.8f);
	lf_entity_set_max_health(LF_ENTITY(r.player), 5000);
	lf_entity_set_health(LF_ENTITY(r.player), 5000);
	/* three orcs: one alone rarely strikes before the meter regenerates */
	orc = spawn(&r, ID_ORC, 0.0f, 0.0f);
	spawn(&r, ID_ORC, 1.6f, 3.4f);
	spawn(&r, ID_ORC, -1.6f, 3.4f);
	staggered = FALSE;
	for (i = 0; i < 60 * 60 && !staggered; i++) {
		lf_entity_manager_update(r.manager, STEP);
		if (lf_poise_peek(LF_ENTITY(r.player)) != NULL)
			lf_poise_update(lf_poise_peek(LF_ENTITY(r.player)), STEP);
		staggered = lf_poise_entity_is_staggered(LF_ENTITY(r.player));
	}
	g_assert_nonnull(lf_poise_peek(LF_ENTITY(r.player)));
	g_assert_true(staggered);
	(void)orc;
	rig_clear(&r);
}

/* ------------------------------------------------------------------ */
/* Techniques                                                           */

static void
test_technique_choice(void)
{
	g_autoptr(LfItemTemplateTable) table = NULL;
	g_autoptr(LfItem) sword = NULL;
	g_autoptr(LfItem) axe = NULL;
	g_autoptr(LfItem) mace = NULL;
	g_autoptr(LfItem) bow = NULL;
	g_autoptr(GError) error = NULL;

	table = lf_ti_template_table();
	sword = lf_item_new_weapon(table, 120 - 113, 0, &error);
	axe = lf_item_new_weapon(table, 128 - 113, 0, &error);
	mace = lf_item_new_weapon(table, 124 - 113, 0, &error);
	bow = lf_item_new_weapon(table, 129 - 113, 0, &error);
	g_assert_no_error(error);

	/* uncharged: nothing */
	g_assert_cmpint(lf_weapon_technique_choose(sword, LF_SWING_DIRECTION_UP, FALSE), ==,
	                LF_WEAPON_TECHNIQUE_NONE);
	/* each weapon's own direction */
	g_assert_cmpint(lf_weapon_technique_choose(sword, LF_SWING_DIRECTION_UP, TRUE), ==,
	                LF_WEAPON_TECHNIQUE_LUNGE);
	g_assert_cmpint(lf_weapon_technique_choose(axe, LF_SWING_DIRECTION_LEFT, TRUE), ==,
	                LF_WEAPON_TECHNIQUE_SWEEP);
	g_assert_cmpint(lf_weapon_technique_choose(mace, LF_SWING_DIRECTION_DOWN, TRUE), ==,
	                LF_WEAPON_TECHNIQUE_STUN_BASH);
	/* another direction: a power attack */
	g_assert_cmpint(lf_weapon_technique_choose(sword, LF_SWING_DIRECTION_DOWN, TRUE), ==,
	                LF_WEAPON_TECHNIQUE_POWER_ATTACK);
	g_assert_cmpint(lf_weapon_technique_choose(axe, LF_SWING_DIRECTION_UP, TRUE), ==,
	                LF_WEAPON_TECHNIQUE_POWER_ATTACK);
	g_assert_cmpint(lf_weapon_technique_choose(NULL, LF_SWING_DIRECTION_DOWN, TRUE), ==,
	                LF_WEAPON_TECHNIQUE_POWER_ATTACK);
	/* the click mode's random direction takes the weapon's own */
	g_assert_cmpint(lf_weapon_technique_choose(mace, LF_SWING_DIRECTION_NONE, TRUE), ==,
	                LF_WEAPON_TECHNIQUE_STUN_BASH);
	g_assert_cmpint(lf_weapon_technique_get_direction(NULL), ==, LF_SWING_DIRECTION_NONE);
	/* bows have none */
	g_assert_cmpint(lf_weapon_technique_choose(bow, LF_SWING_DIRECTION_DOWN, TRUE), ==,
	                LF_WEAPON_TECHNIQUE_NONE);
	/* the table */
	g_assert_cmpint(lf_weapon_technique_get_fatigue(LF_WEAPON_TECHNIQUE_NONE), ==, 0);
	g_assert_cmpint(lf_weapon_technique_get_fatigue(LF_WEAPON_TECHNIQUE_SWEEP), >,
	                lf_weapon_technique_get_fatigue(LF_WEAPON_TECHNIQUE_POWER_ATTACK));
	g_assert_cmpfloat(lf_weapon_technique_get_damage_scale(LF_WEAPON_TECHNIQUE_POWER_ATTACK), >, 1.0f);
	g_assert_cmpfloat(lf_weapon_technique_get_poise_scale(LF_WEAPON_TECHNIQUE_STUN_BASH), >, 2.0f);
	g_assert_cmpfloat(lf_weapon_technique_get_reach_bonus(LF_WEAPON_TECHNIQUE_LUNGE), >, 0.0f);
	g_assert_cmpstr(lf_weapon_technique_get_name(LF_WEAPON_TECHNIQUE_LUNGE), ==, "Lunge");
	g_assert_null(lf_weapon_technique_get_name(LF_WEAPON_TECHNIQUE_NONE));
	g_assert_null(lf_weapon_technique_get_name((LfWeaponTechnique)99));
}

/* the player's session with a weapon of @template in the right hand */
typedef struct {
	LfTsWorld   world;
	LfSession  *session;
	LfMelee    *melee;
	LfPlayer   *player;
	LfItem     *weapon;   /* owned */
	gfloat      tick;
	gfloat      eye[3];
	guint       hits;
	guint       misses;
	gint        damage;
	guint       techniques;
} Duel;

static void
duel_on_hit(
	LfMelee  *melee,
	LfEntity *target,
	gint      damage,
	gpointer  user_data
){
	Duel *d;

	(void)melee;
	(void)target;
	d = (Duel *)user_data;
	d->hits++;
	d->damage += damage;
}

static void
duel_on_miss(
	LfMelee  *melee,
	LfEntity *target,
	gpointer  user_data
){
	(void)melee;
	(void)target;
	((Duel *)user_data)->misses++;
}

static void
duel_on_technique(
	LfMelee           *melee,
	LfWeaponTechnique  technique,
	gpointer           user_data
){
	(void)melee;
	(void)technique;
	((Duel *)user_data)->techniques++;
}

static void
duel_open(
	Duel *d,
	gint  template_index
){
	g_autoptr(LfItemTemplateTable) table = NULL;
	g_autoptr(GError) error = NULL;
	LfItemCollection *items;

	memset(d, 0, sizeof(*d));
	lf_ts_world_setup(&d->world);
	/* a fixed seed: an unseeded session seeds from the clock, and the
	 * damage comparisons of a few dozen rolls then fail now and then */
	g_object_set(d->world.config, "combat-techniques", TRUE, "controls-weapon-swing-mode",
	             LF_WEAPON_SWING_MODE_CLICK, "debug-seed", 1212, NULL);
	d->session = lf_ts_world_new_session(&d->world);
	d->melee = lf_session_get_melee(d->session);
	d->player = lf_session_get_player(d->session);
	table = lf_ti_template_table();
	d->weapon = lf_item_new_weapon(table, template_index - 113, 0, &error);
	g_assert_no_error(error);
	items = lf_entity_get_items(LF_ENTITY(d->player));
	lf_item_collection_add(items, d->weapon);
	g_assert_cmpint(lf_equip_table_equip(lf_entity_get_equipment(LF_ENTITY(d->player)), d->weapon, NULL), ==,
	                LF_EQUIP_SLOT_RIGHT_HAND);
	g_signal_connect(d->melee, "hit", G_CALLBACK(duel_on_hit), d);
	g_signal_connect(d->melee, "miss", G_CALLBACK(duel_on_miss), d);
	g_signal_connect(d->melee, "technique", G_CALLBACK(duel_on_technique), d);
	lf_session_set_player_look(d->session, 0.0f, 0.0f);
	lf_player_motor_get_eye_position(lf_session_get_player_motor(d->session), d->eye);
	lf_melee_toggle_ready(d->melee);
	d->tick = lf_melee_get_anim_time(lf_entity_get_attribute(LF_ENTITY(d->player), LF_ATTRIBUTE_SPEED),
	                                 LF_WEAPON_TYPE_LONG_BLADE, lf_item_is_two_handed(d->weapon));
	lf_entity_set_fatigue(LF_ENTITY(d->player), lf_entity_get_max_fatigue(LF_ENTITY(d->player)));
}

static void
duel_close(Duel *d)
{
	g_clear_object(&d->weapon);
	g_clear_object(&d->session);
	lf_ts_world_teardown(&d->world);
}

/* a sturdy hostile enemy at @distance in front of the eye, @angle off */
static LfEnemy *
duel_foe(
	Duel   *d,
	gfloat  distance,
	gfloat  angle
){
	LfEnemy *enemy;
	gfloat feet[3];

	enemy = (LfEnemy *)g_object_new(LF_TYPE_ENEMY, NULL);
	feet[0] = d->eye[0] + sinf(angle * (gfloat)G_PI / 180.0f) * distance;
	feet[1] = d->eye[1] - 1.7f;
	feet[2] = d->eye[2] + cosf(angle * (gfloat)G_PI / 180.0f) * distance;
	lf_entity_set_position(LF_ENTITY(enemy), feet);
	lf_entity_set_name(LF_ENTITY(enemy), "Dummy");
	lf_entity_set_load_id(LF_ENTITY(enemy), G_GUINT64_CONSTANT(5000) + (guint64)(angle + 360.0f));
	lf_entity_set_max_health(LF_ENTITY(enemy), 100000);
	lf_entity_set_health(LF_ENTITY(enemy), 100000);
	lf_entity_manager_add(lf_session_get_entities(d->session), LF_ENTITY(enemy));
	lf_enemy_set_hostile(enemy, TRUE);
	return enemy;
}

/* one whole swing (plain or charged) */
static gboolean
duel_swing(
	Duel             *d,
	LfSwingDirection  direction,
	gboolean          charged
){
	gboolean started;
	guint i;

	lf_entity_set_fatigue(LF_ENTITY(d->player), lf_entity_get_max_fatigue(LF_ENTITY(d->player)));
	started = charged ? lf_melee_attack_technique(d->melee, direction) : lf_melee_attack(d->melee, direction);
	for (i = 0; i < 40 && lf_melee_is_swinging(d->melee); i++)
		lf_melee_update(d->melee, d->tick * 1.0001f);
	/* the poise and the stagger run with the melee's ticks */
	for (i = 0; i < 4; i++)
		lf_melee_update(d->melee, 0.5f);
	return started;
}

/* a power attack deals more than a plain swing and costs its fatigue */
static void
test_technique_damage_and_fatigue(void)
{
	Duel d;
	LfEnemy *foe;
	gint plain;
	gint power;
	guint plain_hits;
	gint fatigue;
	guint i;

	duel_open(&d, 120);
	foe = duel_foe(&d, 1.3f, 0.0f);

	/* the same number of landed blows, plain and powered */
	for (i = 0; i < 400 && d.hits < 25; i++)
		g_assert_true(duel_swing(&d, LF_SWING_DIRECTION_DOWN, FALSE));
	plain = d.damage;
	plain_hits = d.hits;
	g_assert_cmpuint(d.techniques, ==, 0);
	d.hits = 0;
	d.damage = 0;
	for (i = 0; i < 400 && d.hits < plain_hits; i++) {
		guint k;

		/* one charged swing, its price taken whole */
		lf_entity_set_fatigue(LF_ENTITY(d.player), lf_entity_get_max_fatigue(LF_ENTITY(d.player)));
		fatigue = lf_entity_get_fatigue(LF_ENTITY(d.player));
		g_assert_true(lf_melee_attack_technique(d.melee, LF_SWING_DIRECTION_DOWN));
		g_assert_cmpint(lf_melee_get_technique(d.melee), ==, LF_WEAPON_TECHNIQUE_POWER_ATTACK);
		for (k = 0; k < 40 && lf_melee_is_swinging(d.melee); k++)
			lf_melee_update(d.melee, d.tick * 1.0001f);
		g_assert_cmpint(fatigue - lf_entity_get_fatigue(LF_ENTITY(d.player)), ==,
		                lf_weapon_technique_get_fatigue(LF_WEAPON_TECHNIQUE_POWER_ATTACK) +
		                LF_MELEE_SWING_FATIGUE);
	}
	power = d.damage;
	g_assert_cmpuint(d.techniques, >=, plain_hits);
	g_assert_cmpint(power, >, plain + plain / 5);

	/* too tired: a plain swing, a message */
	lf_entity_set_fatigue(LF_ENTITY(d.player), LF_MELEE_SWING_FATIGUE + 1);
	d.techniques = 0;
	g_assert_true(lf_melee_attack_technique(d.melee, LF_SWING_DIRECTION_DOWN));
	g_assert_cmpint(lf_melee_get_technique(d.melee), ==, LF_WEAPON_TECHNIQUE_NONE);
	g_assert_cmpuint(d.techniques, ==, 0);
	(void)foe;
	duel_close(&d);
}

/* the lunge reaches a foe a plain thrust does not */
static void
test_technique_lunge(void)
{
	Duel d;
	guint i;

	duel_open(&d, 120);
	duel_foe(&d, 3.0f, 0.0f);
	for (i = 0; i < 10; i++)
		duel_swing(&d, LF_SWING_DIRECTION_UP, FALSE);
	g_assert_cmpuint(d.hits, ==, 0);
	for (i = 0; i < 60 && d.hits == 0; i++)
		duel_swing(&d, LF_SWING_DIRECTION_UP, TRUE);
	g_assert_cmpuint(d.hits, >, 0);
	duel_close(&d);
}

/* the axe's sweep strikes both foes in its arc */
static void
test_technique_sweep(void)
{
	Duel d;
	guint i;

	duel_open(&d, 128);
	duel_foe(&d, 1.4f, -35.0f);
	duel_foe(&d, 1.4f, 35.0f);
	d.hits = d.misses = 0;
	g_assert_true(duel_swing(&d, LF_SWING_DIRECTION_LEFT, TRUE));
	/* both were rolled against: two hits or misses */
	g_assert_cmpuint(d.hits + d.misses, ==, 2);
	for (i = 0; i < 40; i++)
		duel_swing(&d, LF_SWING_DIRECTION_LEFT, TRUE);
	g_assert_cmpuint(d.hits + d.misses, ==, 82);
	duel_close(&d);
}

/* the stun bash staggers what it hits; a staggered player cannot swing */
static void
test_technique_stun_bash(void)
{
	Duel d;
	LfEnemy *foe;
	gboolean stunned;
	guint i;

	duel_open(&d, 124);
	foe = duel_foe(&d, 1.3f, 0.0f);
	stunned = FALSE;
	for (i = 0; i < 100 && !stunned; i++) {
		guint hits;

		hits = d.hits;
		lf_melee_attack_technique(d.melee, LF_SWING_DIRECTION_DOWN);
		while (lf_melee_is_swinging(d.melee))
			lf_melee_update(d.melee, d.tick * 1.0001f);
		if (d.hits > hits)
			stunned = lf_poise_entity_is_staggered(LF_ENTITY(foe));
		lf_poise_reset(lf_poise_get_for(LF_ENTITY(foe)));
	}
	g_assert_true(stunned);

	/* the player staggered: no swing until it ends */
	g_assert_true(lf_poise_stagger(lf_poise_get_for(LF_ENTITY(d.player)), 0.0f));
	g_assert_false(lf_melee_attack(d.melee, LF_SWING_DIRECTION_DOWN));
	lf_melee_update(d.melee, LF_POISE_PLAYER_STAGGER + 0.05f);
	g_assert_true(lf_melee_attack(d.melee, LF_SWING_DIRECTION_DOWN));
	duel_close(&d);
}

/* the click mode with techniques: a held click charges, a quick one does not */
static void
test_technique_click_charge(void)
{
	Duel d;
	guint i;

	duel_open(&d, 124);
	duel_foe(&d, 1.3f, 0.0f);
	/* a quick click: a plain swing on its release */
	lf_melee_set_attack_held(d.melee, TRUE);
	lf_melee_update(d.melee, 0.05f);
	g_assert_false(lf_melee_is_swinging(d.melee));
	lf_melee_set_attack_held(d.melee, FALSE);
	lf_melee_update(d.melee, 0.001f);
	g_assert_true(lf_melee_is_swinging(d.melee));
	g_assert_cmpint(lf_melee_get_technique(d.melee), ==, LF_WEAPON_TECHNIQUE_NONE);
	for (i = 0; i < 40 && lf_melee_is_swinging(d.melee); i++)
		lf_melee_update(d.melee, d.tick * 1.0001f);
	/* a held one: charged, the mace's own technique */
	lf_melee_set_attack_held(d.melee, TRUE);
	for (i = 0; i < 50; i++)
		lf_melee_update(d.melee, 0.02f);
	g_assert_cmpfloat(lf_melee_get_charge(d.melee), >=, LF_WEAPON_TECHNIQUE_CHARGE_SECONDS);
	lf_melee_set_attack_held(d.melee, FALSE);
	lf_melee_update(d.melee, 0.001f);
	g_assert_true(lf_melee_is_swinging(d.melee));
	g_assert_cmpint(lf_melee_get_technique(d.melee), ==, LF_WEAPON_TECHNIQUE_STUN_BASH);
	duel_close(&d);
}

/* ------------------------------------------------------------------ */
/* Performance                                                          */

/* the mean of one manager update with 40 orcs fighting, in ms */
static gdouble
measure_forty(gboolean m12)
{
	Rig r;
	gint64 start;
	gdouble ms;
	guint i;

	rig_init(&r);
	g_object_set(r.config, "ai-tactics", m12, "combat-telegraphs", m12, "combat-poise", m12,
	             "ai-prop-cover", m12, NULL);
	room(r.geometry, -40.0f, -40.0f, 40.0f, 40.0f, 5.0f);
	box(r.geometry, -12.0f, 0.0f, -12.0f, -10.0f, 5.0f, -10.0f);
	box(r.geometry, 10.0f, 0.0f, 10.0f, 12.0f, 5.0f, 12.0f);
	rig_finish(&r);
	lf_player_set_god_mode(r.player, TRUE);
	place(LF_ENTITY(r.player), 0.0f, 0.0f);
	for (i = 0; i < 40; i++) {
		gfloat angle;
		gfloat radius;

		angle = (gfloat)i * 2.0f * (gfloat)G_PI / 40.0f;
		radius = 6.0f + (gfloat)(i % 4) * 3.0f;
		spawn(&r, i % 5 == 0 ? ID_ARCHER : ID_ORC, sinf(angle) * radius, cosf(angle) * radius);
	}
	for (i = 0; i < 20; i++) {
		gfloat base[3];

		base[0] = -30.0f + (gfloat)i * 3.0f;
		base[1] = 0.0f;
		base[2] = 25.0f;
		lf_prop_cover_add(lf_prop_cover_get_for(r.collision), 0, base, 0.6f, 3.0f);
	}
	/* warm up: everyone finds the player */
	rig_run(&r, 2.0f);
	start = g_get_monotonic_time();
	for (i = 0; i < 300; i++)
		lf_entity_manager_update(r.manager, STEP);
	ms = (gdouble)(g_get_monotonic_time() - start) / 1000.0 / 300.0;
	rig_clear(&r);
	return ms;
}

static void
test_perf_forty(void)
{
	gdouble classic;
	gdouble tactics;

	classic = measure_forty(FALSE);
	tactics = measure_forty(TRUE);
	g_test_message("40 foes: %.3f ms a tick classic, %.3f ms with tactics, telegraphs, poise and props",
	               classic, tactics);
	/* the M12 layer costs a small multiple of the classic AI in any build */
	g_assert_cmpfloat(tactics, <, classic * 4.0 + 1.0);
	/*
	 * the absolute budget is a release build's: a debug or sanitizer
	 * build (-O0, instrumented) measures its own overhead, not the AI's
	 */
#if defined(NDEBUG) && !defined(__SANITIZE_ADDRESS__)
	g_assert_cmpfloat(tactics, <, PERF_BUDGET_MS);
#endif
}

int
main(
	int    argc,
	char **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/tactics/options/default", test_options_default);
	g_test_add_func("/tactics/strike-timing", test_strike_timing);
	g_test_add_func("/tactics/tokens-and-ring", test_tokens_and_ring);
	g_test_add_func("/tactics/navigator/flee-grid", test_navigator_grid);
	g_test_add_func("/tactics/navigator/flee-mesh", test_navigator_mesh);
	g_test_add_func("/tactics/allies/alert", test_allies_alert);
	g_test_add_func("/tactics/cover/selection", test_cover_selection);
	g_test_add_func("/tactics/cover/archer", test_archer_uses_cover);
	g_test_add_func("/tactics/props/index", test_prop_index);
	g_test_add_func("/tactics/props/grid", test_prop_grid);
	g_test_add_func("/tactics/props/sight-and-arrows", test_prop_blocks_sight_and_arrows);
	g_test_add_func("/tactics/poise/spells", test_poise_spells);
	g_test_add_func("/tactics/telegraph/enemy-techniques", test_enemy_techniques);
	g_test_add_func("/tactics/telegraph/timing", test_telegraph_timing);
	g_test_add_func("/tactics/telegraph/dodge", test_telegraph_dodge);
	g_test_add_func("/tactics/telegraph/holds-knockback", test_telegraph_holds_knockback);
	g_test_add_func("/tactics/poise/thresholds", test_poise_thresholds);
	g_test_add_func("/tactics/poise/blow-weights", test_poise_blow_weights);
	g_test_add_func("/tactics/poise/player-staggers", test_poise_player_staggers);
	g_test_add_func("/tactics/technique/choice", test_technique_choice);
	g_test_add_func("/tactics/technique/damage-and-fatigue", test_technique_damage_and_fatigue);
	g_test_add_func("/tactics/technique/lunge", test_technique_lunge);
	g_test_add_func("/tactics/technique/sweep", test_technique_sweep);
	g_test_add_func("/tactics/technique/stun-bash", test_technique_stun_bash);
	g_test_add_func("/tactics/technique/click-charge", test_technique_click_charge);
	g_test_add_func("/tactics/perf/forty-foes", test_perf_forty);
	return g_test_run();
}
