/*
 * test-gaps-nav-npcs.c - the gaps unit G2: ladders and swimming offline,
 *                        non-combatants and followers
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hermetic: hand-built collision levels and the built-in enemy table.
 *
 *   - ladders (U12.1): a commanded body (a companion) walks to a gallery
 *     reached only by a ladder: with the ladder links on (ai.climb-ladders)
 *     it climbs up and stands on the gallery, and down again; with them
 *     off it never leaves the floor; the option defaults to classic (off);
 *   - steeds (U10.3): a follow step into a wall turns round it, a step
 *     boxed in on every side waits, a clear one is kept;
 *   - staff spots (U13.5): on a floor with a counter and a pit, the hires
 *     stand on the anchor's floor, its side of the counter, apart.
 */

#include <librefall.h>
#include "entity/lf-nav-mesh-private.h"
#include "estate/lf-estate-private.h"
#include "living/lf-living-private.h"
#include <glib/gstdio.h>
#include <math.h>
#include <string.h>

#define ID_ORC (7)
#define STEP   (1.0f / 60.0f)

/* ------------------------------------------------------------------ */
/* Geometry                                                             */

static void
tri(
	LfCollisionGeometry *g,
	guint32 tag,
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
	lf_collision_geometry_append_triangle(g, a, b, c, tag);
}

/* an axis-aligned box of twelve triangles with tag @t */
static void
tagged_box(
	LfCollisionGeometry *g,
	guint32 t,
	gfloat x0, gfloat y0, gfloat z0,
	gfloat x1, gfloat y1, gfloat z1
){
	tri(g, t, x0, y0, z0, x1, y0, z0, x1, y0, z1);
	tri(g, t, x0, y0, z0, x1, y0, z1, x0, y0, z1);
	tri(g, t, x0, y1, z0, x1, y1, z1, x1, y1, z0);
	tri(g, t, x0, y1, z0, x0, y1, z1, x1, y1, z1);
	tri(g, t, x0, y0, z0, x0, y1, z1, x0, y1, z0);
	tri(g, t, x0, y0, z0, x0, y0, z1, x0, y1, z1);
	tri(g, t, x1, y0, z0, x1, y1, z0, x1, y1, z1);
	tri(g, t, x1, y0, z0, x1, y1, z1, x1, y0, z1);
	tri(g, t, x0, y0, z0, x1, y1, z0, x1, y0, z0);
	tri(g, t, x0, y0, z0, x0, y1, z0, x1, y1, z0);
	tri(g, t, x0, y0, z1, x1, y0, z1, x1, y1, z1);
	tri(g, t, x0, y0, z1, x1, y1, z1, x0, y1, z1);
}

static void
box(
	LfCollisionGeometry *g,
	gfloat x0, gfloat y0, gfloat z0,
	gfloat x1, gfloat y1, gfloat z1
){
	tagged_box(g, LF_COLLISION_TAG_STATIC, x0, y0, z0, x1, y1, z1);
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
	r->random = lf_random_new(4242);
	r->catalog = lf_enemy_catalog_new(lf_tables_get_default(), NULL, NULL, &error);
	g_assert_no_error(error);
	r->manager = lf_entity_manager_new(r->config, r->hooks, NULL, r->catalog, r->random);
	r->player = lf_player_new("Leader", NULL);
	lf_entity_set_hook_bus(LF_ENTITY(r->player), r->hooks);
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

static LfEnemy *
spawn(
	Rig          *r,
	gint          mobile_id,
	const gfloat *feet
){
	g_autoptr(GError) error = NULL;
	LfEnemy *enemy;

	enemy = lf_entity_manager_spawn_enemy(r->manager, mobile_id, feet, &error);
	g_assert_no_error(error);
	g_assert_nonnull(enemy);
	return enemy;
}

/* ------------------------------------------------------------------ */
/* Ladders (U12.1)                                                      */

/*
 * A floor (x 0 .. 6, z 0 .. 10, top y 0) in front of a gallery (a block
 * z 10 .. 18, top y 4) and a ladder up the gallery's face at x = 3.
 */
static LfNavMesh *
ladder_rig(Rig *r)
{
	g_autoptr(GError) error = NULL;
	LfNavMesh *mesh;

	box(r->geometry, 0.0f, -1.0f, 0.0f, 6.0f, 0.0f, 10.0f);
	box(r->geometry, 0.0f, 0.0f, 10.0f, 6.0f, 4.0f, 18.0f);
	tagged_box(r->geometry, LF_COLLISION_TAG_LADDER, 2.5f, 0.0f, 9.8f, 3.5f, 4.0f, 10.0f);
	rig_finish(r);
	mesh = lf_nav_mesh_new();
	g_assert_true(lf_nav_mesh_bake(mesh, r->geometry, r->collision, NULL, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_nav_mesh_get_ladder_count(mesh), ==, 1);
	lf_nav_mesh_attach(mesh, r->collision, NULL);
	return mesh;
}

/* the body walks to @goal (commanded) for at most @seconds; TRUE when it
 * came within a metre (flat) and half a metre in height */
static gboolean
walk_to(
	Rig          *r,
	LfEnemy      *body,
	const gfloat *goal,
	gfloat        seconds,
	gboolean     *climbed
){
	LfEnemyAi *ai;
	gfloat feet[3];
	guint i;

	ai = lf_enemy_get_ai(body);
	lf_enemy_ai_command_move(ai, goal, 0.6f, FALSE);
	for (i = 0; i < (guint)(seconds / STEP); i++) {
		lf_entity_manager_update(r->manager, STEP);
		if (climbed != NULL && lf_enemy_ai_is_climbing(ai))
			*climbed = TRUE;
		lf_entity_get_position(LF_ENTITY(body), feet);
		if (sqrtf((feet[0] - goal[0]) * (feet[0] - goal[0]) + (feet[2] - goal[2]) * (feet[2] - goal[2])) <= 1.0f &&
		    fabsf(feet[1] - goal[1]) <= 0.5f)
			return TRUE;
	}
	return FALSE;
}

static void
test_ladder_climb(void)
{
	g_autoptr(LfNavMesh) mesh = NULL;
	const gfloat start[3] = { 3.0f, 0.0f, 4.0f };
	const gfloat gallery[3] = { 3.0f, 4.0f, 14.0f };
	const gfloat floor_spot[3] = { 4.0f, 0.0f, 3.0f };
	LfEnemy *body;
	LfEnemyAi *ai;
	gboolean climbed;
	gboolean option;
	Rig r;

	rig_init(&r);
	/* classic: nobody climbs */
	g_object_get(r.config, "ai-climb-ladders", &option, NULL);
	g_assert_false(option);
	mesh = ladder_rig(&r);
	g_assert_false(lf_nav_mesh_get_ladders_enabled(mesh));
	body = spawn(&r, ID_ORC, start);
	ai = lf_enemy_get_ai(body);
	lf_enemy_ai_set_commanded(ai, TRUE);

	/* --- ladders off: it stays on the floor --- */
	climbed = FALSE;
	g_assert_false(walk_to(&r, body, gallery, 6.0f, &climbed));
	g_assert_false(climbed);
	g_assert_cmpuint(lf_enemy_ai_get_climb_count(ai), ==, 0);

	/* --- ladders on: up the ladder onto the gallery --- */
	lf_nav_mesh_set_ladders_enabled(mesh, TRUE);
	g_assert_true(lf_nav_mesh_get_ladders_enabled(mesh));
	climbed = FALSE;
	g_assert_true(walk_to(&r, body, gallery, 20.0f, &climbed));
	g_assert_true(climbed);
	g_assert_cmpuint(lf_enemy_ai_get_climb_count(ai), ==, 1);
	g_assert_false(lf_enemy_ai_is_climbing(ai));

	/* --- and down again (the drop is beyond a walker's) --- */
	climbed = FALSE;
	g_assert_true(walk_to(&r, body, floor_spot, 20.0f, &climbed));
	g_assert_true(climbed);
	g_assert_cmpuint(lf_enemy_ai_get_climb_count(ai), ==, 2);
	rig_clear(&r);
}

/* ------------------------------------------------------------------ */
/* Steeds (U10.3)                                                       */

static void
test_steed_avoid(void)
{
	g_autoptr(LfCollisionGeometry) g = lf_collision_geometry_new();
	g_autoptr(LfCollisionGeometry) boxed = lf_collision_geometry_new();
	g_autoptr(LfCollisionWorld) collision = NULL;
	g_autoptr(LfCollisionWorld) pen = NULL;
	g_autoptr(GError) error = NULL;
	const gfloat before[3] = { 0.0f, 0.0f, 0.0f };
	gfloat where[3];
	gfloat heading;

	/* a wall across the way ahead (z 0.5 .. 0.7, x -1 .. 1) */
	box(g, -1.0f, 0.0f, 0.5f, 1.0f, 3.0f, 0.7f);
	collision = lf_collision_world_new();
	g_assert_true(lf_collision_world_set_static(collision, g, &error));
	g_assert_no_error(error);

	/* a clear step is kept */
	where[0] = -1.0f;
	where[1] = 0.0f;
	where[2] = -1.0f;
	heading = 0.0f;
	g_assert_true(lf_steed_avoid(collision, before, where, &heading, NULL, NULL));
	g_assert_cmpfloat(where[0], ==, -1.0f);
	g_assert_cmpfloat(where[2], ==, -1.0f);
	/* into the wall: turned along it (90 degrees), the same length */
	where[0] = 0.0f;
	where[1] = 0.0f;
	where[2] = 1.0f;
	g_assert_true(lf_steed_avoid(collision, before, where, &heading, NULL, NULL));
	g_assert_cmpfloat(fabsf(where[2]), <, 0.5f);
	g_assert_cmpfloat(fabsf(sqrtf(where[0] * where[0] + where[2] * where[2]) - 1.0f), <, 0.01f);
	/* no collision world: nothing blocks */
	where[0] = 0.0f;
	where[2] = 1.0f;
	g_assert_true(lf_steed_avoid(NULL, before, where, &heading, NULL, NULL));
	g_assert_cmpfloat(where[2], ==, 1.0f);

	/* boxed in on every side: it waits where it stood */
	box(boxed, -1.0f, 0.0f, 0.5f, 1.0f, 3.0f, 0.7f);
	box(boxed, -1.0f, 0.0f, -0.7f, 1.0f, 3.0f, -0.5f);
	box(boxed, 0.5f, 0.0f, -1.0f, 0.7f, 3.0f, 1.0f);
	box(boxed, -0.7f, 0.0f, -1.0f, -0.5f, 3.0f, 1.0f);
	pen = lf_collision_world_new();
	g_assert_true(lf_collision_world_set_static(pen, boxed, &error));
	g_assert_no_error(error);
	where[0] = 0.0f;
	where[1] = 0.0f;
	where[2] = 1.0f;
	g_assert_false(lf_steed_avoid(pen, before, where, &heading, NULL, NULL));
	g_assert_cmpfloat(where[0], ==, 0.0f);
	g_assert_cmpfloat(where[2], ==, 0.0f);
}

/* ------------------------------------------------------------------ */
/* Staff spots (U13.5)                                                  */

/*
 * A shop floor (x -5 .. 5, z -5 .. 5, top y 0) with a counter wall along
 * z = 1 (x -5 .. 5) and a sunken pit (x 2 .. 5, z -5 .. 1, floor y -2):
 * the hires stand on the shopkeeper's floor, on its side of the counter,
 * apart, never in the pit; without collision the plain ring.
 */
static void
test_staff_spots(void)
{
	g_autoptr(LfCollisionGeometry) g = lf_collision_geometry_new();
	g_autoptr(LfCollisionWorld) collision = NULL;
	g_autoptr(GError) error = NULL;
	const gfloat anchor[3] = { -1.0f, 0.0f, -2.0f };
	gfloat spots[4][3];
	guint i;
	guint j;

	box(g, -5.0f, -1.0f, -5.0f, 2.0f, 0.0f, 5.0f);
	box(g, 2.0f, -1.0f, 1.0f, 5.0f, 0.0f, 5.0f);
	box(g, 2.0f, -3.0f, -5.0f, 5.0f, -2.0f, 1.0f);
	box(g, -5.0f, 0.0f, 0.9f, 5.0f, 2.0f, 1.1f);
	collision = lf_collision_world_new();
	g_assert_true(lf_collision_world_set_static(collision, g, &error));
	g_assert_no_error(error);
	for (i = 0; i < 4; i++) {
		g_assert_true(lf_staff_npc_spot(collision, anchor, i, spots[i]));
		/* the anchor's floor (not the pit), its side of the counter */
		g_assert_cmpfloat(fabsf(spots[i][1]), <, 0.05f);
		g_assert_cmpfloat(spots[i][2], <, 0.9f);
		g_assert_false(spots[i][0] > 2.0f && spots[i][2] < 1.0f);
		for (j = 0; j < i; j++)
			g_assert_cmpfloat(hypotf(spots[i][0] - spots[j][0], spots[i][2] - spots[j][2]), >, 0.3f);
	}
	/* no collision: the plain ring, 1.4 m out first */
	g_assert_true(lf_staff_npc_spot(NULL, anchor, 0, spots[0]));
	g_assert_cmpfloat(fabsf(hypotf(spots[0][0] - anchor[0], spots[0][2] - anchor[2]) - 1.4f), <, 0.01f);
}

/* ------------------------------------------------------------------ */
/* Poses (U13.6)                                                        */

/* a bench (top 0.45), a table (top 0.8) and a bed (top 0.55) on a floor at 0 */
static void
test_poses(void)
{
	g_autoptr(LfCollisionGeometry) g = lf_collision_geometry_new();
	g_autoptr(LfCollisionWorld) collision = NULL;
	g_autoptr(GError) error = NULL;
	const gfloat bench[3] = { 1.0f, 0.0f, 1.0f };
	const gfloat table[3] = { 4.0f, 0.0f, 1.0f };
	const gfloat floor_spot[3] = { 7.0f, 0.0f, 7.0f };
	const gfloat bed[3] = { 1.0f, 0.0f, 6.0f };
	gfloat seat;

	box(g, -1.0f, -1.0f, -1.0f, 10.0f, 0.0f, 10.0f);
	box(g, 0.5f, 0.0f, 0.7f, 1.5f, 0.45f, 1.3f);
	box(g, 3.5f, 0.0f, 0.5f, 4.5f, 0.8f, 1.5f);
	box(g, 0.5f, 0.0f, 5.0f, 1.5f, 0.55f, 7.0f);
	collision = lf_collision_world_new();
	g_assert_true(lf_collision_world_set_static(collision, g, &error));
	g_assert_no_error(error);

	/* a bench is a seat, a table and the floor are not */
	g_assert_true(lf_living_find_seat(collision, bench, 0.0f, &seat));
	g_assert_cmpfloat(fabsf(seat - 0.45f), <, 0.02f);
	g_assert_false(lf_living_find_seat(collision, table, 0.0f, NULL));
	g_assert_false(lf_living_find_seat(collision, floor_spot, 0.0f, NULL));
	g_assert_false(lf_living_find_seat(NULL, bench, 0.0f, NULL));
	/* a seated billboard of 1.8 sinks a fifth of its height into the seat */
	g_assert_cmpfloat(fabsf(lf_living_sit_height(0.45f, 1.8f) - 0.09f), <, 0.001f);
	/* the bed's top, half a metre without one */
	g_assert_cmpfloat(fabsf(lf_living_bed_top(collision, bed, 0.0f) - 0.55f), <, 0.02f);
	g_assert_cmpfloat(lf_living_bed_top(collision, floor_spot, 0.0f), ==, 0.5f);
	g_assert_cmpfloat(lf_living_bed_top(NULL, bed, 0.0f), ==, 0.5f);
}

int
main(
	int    argc,
	char **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/gaps-nav-npcs/ladder-climb", test_ladder_climb);
	g_test_add_func("/gaps-nav-npcs/steed-avoid", test_steed_avoid);
	g_test_add_func("/gaps-nav-npcs/staff-spots", test_staff_spots);
	g_test_add_func("/gaps-nav-npcs/poses", test_poses);
	return g_test_run();
}
