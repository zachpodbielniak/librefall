/*
 * test-automap.c - automap discovery, persistence, view and town layout (headless)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M8 lane (automap, U8.3).  Synthetic collision geometry (a corridor of
 * floor quads running north) checks the segmentation, the discovery
 * rays (reach, occluders, entrance), visited-this-run and the scan
 * rate; the save state round-trips and rejects damaged input; the view
 * camera, slicing and palette are checked against hand-computed values;
 * a synthetic RMB (lf_tb_rmb with patched building types and automap
 * bytes) checks the town layout, labels and coordinate mapping; the
 * fixture world drives the automap through a session (dungeon space,
 * town) and both windows through a headless UI manager.
 */

#include <librefall.h>
#include <math.h>
#include <string.h>

#include "fixtures/lf-test-blocks.h"
#include "fixtures/lf-test-session.h"

#define EPS (1e-3f)

/* RMB record offsets (lf-block.c) */
#define RMB_BUILDING_DATA (643)
#define RMB_BUILDING_SIZE (26)
#define RMB_TYPE_OFFSET   (24)
#define RMB_AUTOMAP       (2251)

/* ------------------------------------------------------------------ */
/* synthetic geometry                                                  */
/* ------------------------------------------------------------------ */

/* a horizontal quad (two triangles) at height @y */
static void
add_floor_quad(
	LfCollisionGeometry *geometry,
	gfloat               x0,
	gfloat               z0,
	gfloat               x1,
	gfloat               z1,
	gfloat               y
){
	gfloat a[3] = { x0, y, z0 };
	gfloat b[3] = { x1, y, z0 };
	gfloat c[3] = { x1, y, z1 };
	gfloat d[3] = { x0, y, z1 };

	lf_collision_geometry_append_triangle(geometry, a, b, c, LF_COLLISION_TAG_STATIC);
	lf_collision_geometry_append_triangle(geometry, a, c, d, LF_COLLISION_TAG_STATIC);
}

/* a vertical quad across the corridor at @z */
static void
add_wall_quad(
	LfCollisionGeometry *geometry,
	gfloat               x0,
	gfloat               x1,
	gfloat               z,
	gfloat               height
){
	gfloat a[3] = { x0, 0.0f, z };
	gfloat b[3] = { x1, 0.0f, z };
	gfloat c[3] = { x1, height, z };
	gfloat d[3] = { x0, height, z };

	lf_collision_geometry_append_triangle(geometry, a, b, c, LF_COLLISION_TAG_STATIC);
	lf_collision_geometry_append_triangle(geometry, a, c, d, LF_COLLISION_TAG_STATIC);
}

/*
 * corridor:
 * Floor quads 4 m wide (x -2 .. 2), 2 m long, from z +20 (south) to
 * z -60 (north), at y 0.
 */
static LfCollisionGeometry *
corridor(void)
{
	LfCollisionGeometry *geometry;
	gfloat z;

	geometry = lf_collision_geometry_new();
	for (z = 20.0f; z > -60.0f; z -= 2.0f)
		add_floor_quad(geometry, -2.0f, z, 2.0f, z - 2.0f, 0.0f);
	return geometry;
}

static LfAutomapGeometry *
corridor_automap_geometry(void)
{
	g_autoptr(LfCollisionGeometry) collision = NULL;
	LfAutomapGeometry *geometry;

	collision = corridor();
	geometry = lf_automap_geometry_new();
	lf_automap_geometry_add_collision(geometry, collision, LF_AUTOMAP_CELL_SIZE);
	return geometry;
}

/* the segment of the floor under (x, z) */
static guint
segment_at(
	LfAutomapGeometry *geometry,
	gfloat             x,
	gfloat             z
){
	const gfloat down[3] = { 0.0f, -1.0f, 0.0f };
	gfloat origin[3];
	guint segment;

	origin[0] = x;
	origin[1] = 5.0f;
	origin[2] = z;
	g_assert_true(lf_automap_geometry_raycast(geometry, origin, down, 10.0f, &segment, NULL));
	return segment;
}

/* ------------------------------------------------------------------ */
/* geometry                                                            */
/* ------------------------------------------------------------------ */

static void
test_classify(void)
{
	const gfloat a[3] = { 0.0f, 0.0f, 0.0f };
	const gfloat b[3] = { 1.0f, 0.0f, 0.0f };
	const gfloat c[3] = { 0.0f, 0.0f, 1.0f };
	const gfloat up[3] = { 0.0f, 1.0f, 0.0f };
	const gfloat steep[3] = { 1.0f, 2.0f, 0.0f };

	/* both windings of a floor are floors (winding is unreliable) */
	g_assert_cmpint(lf_automap_surface_classify(a, b, c), ==, LF_AUTOMAP_SURFACE_FLOOR);
	g_assert_cmpint(lf_automap_surface_classify(a, c, b), ==, LF_AUTOMAP_SURFACE_FLOOR);
	g_assert_cmpint(lf_automap_surface_classify(a, b, up), ==, LF_AUTOMAP_SURFACE_WALL);
	g_assert_cmpint(lf_automap_surface_classify(a, steep, c), ==, LF_AUTOMAP_SURFACE_WALL);
	/* degenerate */
	g_assert_cmpint(lf_automap_surface_classify(a, a, b), ==, LF_AUTOMAP_SURFACE_WALL);
	g_assert_cmpstr(lf_enum_to_nick(LF_TYPE_AUTOMAP_SURFACE, LF_AUTOMAP_SURFACE_DOOR), ==, "door");
}

/*
 * Two quads sharing an edge inside one cell form one segment; a quad in
 * the same cell without a shared corner is another; a quad in another
 * cell is a third.  Water and ladder tags keep their surfaces.
 */
static void
test_segmentation(void)
{
	g_autoptr(LfCollisionGeometry) collision = NULL;
	g_autoptr(LfAutomapGeometry) geometry = NULL;
	LfAutomapSurface surface;
	guint segment;
	gfloat min[3];
	gfloat max[3];
	gfloat w0[3] = { 10.0f, 0.0f, 0.5f };
	gfloat w1[3] = { 11.0f, 0.0f, 0.5f };
	gfloat w2[3] = { 10.5f, 0.0f, 1.5f };
	gfloat l0[3] = { 20.0f, 0.0f, 0.5f };
	gfloat l1[3] = { 20.0f, 1.0f, 0.5f };
	gfloat l2[3] = { 20.0f, 0.5f, 1.5f };
	guint added;

	collision = lf_collision_geometry_new();
	add_floor_quad(collision, 0.0f, 0.0f, 1.0f, 1.0f, 0.0f);   /* cell (0,0,0) */
	add_floor_quad(collision, 1.0f, 0.0f, 2.0f, 1.0f, 0.0f);   /* shares the edge x = 1 */
	add_floor_quad(collision, 3.0f, 2.0f, 3.5f, 2.5f, 0.0f);   /* same cell, apart */
	add_floor_quad(collision, 4.5f, 0.0f, 5.5f, 1.0f, 0.0f);   /* cell (1,0,0) */
	lf_collision_geometry_append_triangle(collision, w0, w1, w2, LF_COLLISION_TAG_WATER);
	lf_collision_geometry_append_triangle(collision, l0, l1, l2, LF_COLLISION_TAG_LADDER);

	geometry = lf_automap_geometry_new();
	added = lf_automap_geometry_add_collision(geometry, collision, 4.0f);
	g_assert_cmpuint(added, ==, 5);
	g_assert_cmpuint(lf_automap_geometry_get_segment_count(geometry), ==, 5);
	g_assert_cmpuint(lf_automap_geometry_get_triangle_count(geometry), ==, 10);

	/* numbering follows the first triangle of each segment */
	g_assert_cmpuint(segment_at(geometry, 0.5f, 0.5f), ==, 0);
	g_assert_cmpuint(segment_at(geometry, 1.5f, 0.5f), ==, 0);
	g_assert_cmpuint(segment_at(geometry, 3.2f, 2.2f), ==, 1);
	g_assert_cmpuint(segment_at(geometry, 5.0f, 0.5f), ==, 2);

	g_assert_true(lf_automap_geometry_get_triangle(geometry, 8, NULL, &surface, &segment));
	g_assert_cmpint(surface, ==, LF_AUTOMAP_SURFACE_WATER);
	g_assert_cmpuint(segment, ==, 3);
	g_assert_true(lf_automap_geometry_get_triangle(geometry, 9, NULL, &surface, &segment));
	g_assert_cmpint(surface, ==, LF_AUTOMAP_SURFACE_LADDER);
	g_assert_false(lf_automap_geometry_get_triangle(geometry, 10, NULL, NULL, NULL));

	g_assert_true(lf_automap_geometry_get_segment_bounds(geometry, 0, min, max));
	g_assert_cmpfloat_with_epsilon(min[0], 0.0f, EPS);
	g_assert_cmpfloat_with_epsilon(max[0], 2.0f, EPS);
	g_assert_false(lf_automap_geometry_get_segment_bounds(geometry, 99, min, max));
	g_assert_true(lf_automap_geometry_get_bounds(geometry, min, max));
	g_assert_cmpfloat_with_epsilon(max[0], 20.0f, EPS);

	/* deterministic: the same input gives the same segments */
	{
		g_autoptr(LfAutomapGeometry) again = NULL;
		const guint32 *a;
		const guint32 *b;
		guint na;
		guint nb;

		again = lf_automap_geometry_new();
		lf_automap_geometry_add_collision(again, collision, 4.0f);
		a = lf_automap_geometry_get_segments(geometry, &na);
		b = lf_automap_geometry_get_segments(again, &nb);
		g_assert_cmpuint(na, ==, nb);
		g_assert_cmpmem(a, na * sizeof(guint32), b, nb * sizeof(guint32));
	}
}

static void
test_explicit_segments(void)
{
	g_autoptr(LfAutomapGeometry) geometry = NULL;
	const gfloat a[3] = { 0.0f, 0.0f, 0.0f };
	const gfloat b[3] = { 1.0f, 0.0f, 0.0f };
	const gfloat c[3] = { 0.0f, 0.0f, 1.0f };
	const gfloat bad[3] = { NAN, 0.0f, 0.0f };
	const gfloat origin[3] = { 0.2f, 1.0f, 0.2f };
	const gfloat down[3] = { 0.0f, -1.0f, 0.0f };
	guint segment;
	gfloat distance;

	geometry = lf_automap_geometry_new();
	g_assert_false(lf_automap_geometry_raycast(geometry, origin, down, 5.0f, &segment, NULL));
	g_assert_cmpuint(segment, ==, LF_AUTOMAP_SEGMENT_NONE);

	segment = lf_automap_geometry_new_segment(geometry);
	g_assert_cmpuint(segment, ==, 0);
	g_assert_true(lf_automap_geometry_add_triangle(geometry, segment, a, b, c,
	                                               LF_AUTOMAP_SURFACE_DOOR));
	g_test_expect_message(G_LOG_DOMAIN, G_LOG_LEVEL_WARNING, "*non-finite*");
	g_assert_false(lf_automap_geometry_add_triangle(geometry, segment, a, bad, c,
	                                                LF_AUTOMAP_SURFACE_WALL));
	g_test_assert_expected_messages();
	g_assert_cmpuint(lf_automap_geometry_get_triangle_count(geometry), ==, 1);

	g_assert_true(lf_automap_geometry_raycast(geometry, origin, down, 5.0f, &segment, &distance));
	g_assert_cmpuint(segment, ==, 0);
	g_assert_cmpfloat_with_epsilon(distance, 1.0f, EPS);
	g_assert_false(lf_automap_geometry_raycast(geometry, origin, down, 0.5f, NULL, NULL));
}

/* ------------------------------------------------------------------ */
/* discovery                                                           */
/* ------------------------------------------------------------------ */

static void
on_changed(
	LfAutomap *automap,
	gpointer   user_data
){
	(void)automap;
	(*(guint *)user_data)++;
}

/*
 * Facing north from (0, 1.6, -1): the floor below and ahead within the
 * view reach is revealed, the floor 45 m ahead and the floor behind are
 * not.  Everything revealed is visited; re-entering keeps the reveal
 * and clears the visits.
 */
static void
test_reveal(void)
{
	g_autoptr(LfAutomapGeometry) geometry = NULL;
	g_autoptr(LfAutomap) automap = NULL;
	const gfloat eye[3] = { 0.0f, 1.6f, -1.0f };
	guint changed;
	guint fresh;
	guint here;
	guint ahead;
	guint far_ahead;
	guint behind;

	geometry = corridor_automap_geometry();
	automap = lf_automap_new();
	changed = 0;
	g_signal_connect(automap, "changed", G_CALLBACK(on_changed), &changed);

	/* outside a space nothing is scanned */
	g_assert_cmpuint(lf_automap_scan(automap, eye, 180.0f, 0.0f, NULL), ==, 0);

	lf_automap_set_space(automap, "dungeon:1,2", geometry, NULL);
	g_assert_cmpstr(lf_automap_get_space_key(automap), ==, "dungeon:1,2");
	g_assert_true(lf_automap_get_geometry(automap) == geometry);
	g_assert_cmpuint(lf_automap_get_revealed_count(automap), ==, 0);
	changed = 0;

	fresh = lf_automap_scan(automap, eye, 180.0f, 0.0f, NULL);
	g_assert_cmpuint(fresh, >, 0);
	g_assert_cmpuint(changed, ==, 1);
	g_assert_cmpuint(lf_automap_get_revealed_count(automap), ==, fresh);

	here = segment_at(geometry, 0.0f, -1.0f);
	ahead = segment_at(geometry, 0.0f, -20.0f);
	far_ahead = segment_at(geometry, 0.0f, -45.0f);
	behind = segment_at(geometry, 0.0f, 15.0f);
	g_assert_true(lf_automap_is_revealed(automap, here));
	g_assert_true(lf_automap_is_revealed(automap, ahead));
	g_assert_true(lf_automap_is_visited(automap, ahead));
	g_assert_false(lf_automap_is_revealed(automap, far_ahead));
	g_assert_false(lf_automap_is_revealed(automap, behind));

	/* a second scan from the same place finds nothing new */
	changed = 0;
	g_assert_cmpuint(lf_automap_scan(automap, eye, 180.0f, 0.0f, NULL), ==, 0);
	g_assert_cmpuint(changed, ==, 0);

	/* turning round reveals the floor behind */
	g_assert_cmpuint(lf_automap_scan(automap, eye, 0.0f, 0.0f, NULL), >, 0);
	g_assert_true(lf_automap_is_revealed(automap, behind));

	/* re-entering: still revealed, no longer visited */
	lf_automap_set_space(automap, NULL, NULL, NULL);
	g_assert_null(lf_automap_get_space_key(automap));
	g_assert_false(lf_automap_is_revealed(automap, here));
	lf_automap_set_space(automap, "dungeon:1,2", geometry, NULL);
	g_assert_true(lf_automap_is_revealed(automap, ahead));
	g_assert_false(lf_automap_is_visited(automap, ahead));
	lf_automap_scan(automap, eye, 180.0f, 0.0f, NULL);
	g_assert_true(lf_automap_is_visited(automap, ahead));

	/* reveal all / hide all, out of range segments */
	lf_automap_reveal_all(automap);
	g_assert_cmpuint(lf_automap_get_revealed_count(automap), ==,
	                 lf_automap_geometry_get_segment_count(geometry));
	lf_automap_hide_all(automap);
	g_assert_cmpuint(lf_automap_get_revealed_count(automap), ==, 0);
	g_assert_true(lf_automap_reveal_segment(automap, far_ahead));
	g_assert_false(lf_automap_reveal_segment(automap, far_ahead));
	g_assert_false(lf_automap_reveal_segment(automap, 100000));
	g_assert_false(lf_automap_is_revealed(automap, 100000));
}

/*
 * A door (in the collision world, not in the automap geometry) across
 * the corridor 8 m ahead stops the view rays: the floor beyond stays
 * hidden, the floor before it is revealed.
 */
static void
test_occluders(void)
{
	g_autoptr(LfAutomapGeometry) geometry = NULL;
	g_autoptr(LfAutomap) automap = NULL;
	g_autoptr(LfCollisionGeometry) solid = NULL;
	g_autoptr(LfCollisionWorld) world = NULL;
	g_autoptr(GError) error = NULL;
	const gfloat eye[3] = { 0.0f, 1.6f, -1.0f };

	geometry = corridor_automap_geometry();
	solid = corridor();
	add_wall_quad(solid, -20.0f, 20.0f, -8.0f, 6.0f);
	world = lf_collision_world_new();
	g_assert_true(lf_collision_world_set_static(world, solid, &error));
	g_assert_no_error(error);

	automap = lf_automap_new();
	lf_automap_set_space(automap, "dungeon:3,4", geometry, NULL);
	lf_automap_scan(automap, eye, 180.0f, 0.0f, world);
	g_assert_true(lf_automap_is_revealed(automap, segment_at(geometry, 0.0f, -5.0f)));
	g_assert_false(lf_automap_is_revealed(automap, segment_at(geometry, 0.0f, -15.0f)));
	g_assert_false(lf_automap_is_revealed(automap, segment_at(geometry, 0.0f, -25.0f)));

	/* without the door the same scan reaches beyond */
	lf_automap_scan(automap, eye, 180.0f, 0.0f, NULL);
	g_assert_true(lf_automap_is_revealed(automap, segment_at(geometry, 0.0f, -15.0f)));
}

/* the entrance is discovered in sight within 100 m, not behind a wall */
static void
test_entrance(void)
{
	g_autoptr(LfAutomapGeometry) geometry = NULL;
	g_autoptr(LfAutomap) automap = NULL;
	g_autoptr(LfCollisionGeometry) collision = NULL;
	const gfloat entrance[3] = { 0.0f, 0.0f, -30.0f };
	const gfloat elsewhere[3] = { 5.0f, 5.0f, 5.0f };
	const gfloat near_eye[3] = { 0.0f, 1.6f, -1.0f };
	const gfloat behind_wall[3] = { 0.0f, 1.6f, 10.0f };
	gfloat where[3];
	gboolean discovered;

	collision = corridor();
	add_wall_quad(collision, -3.0f, 3.0f, 5.0f, 4.0f);
	geometry = lf_automap_geometry_new();
	lf_automap_geometry_add_collision(geometry, collision, LF_AUTOMAP_CELL_SIZE);

	automap = lf_automap_new();
	g_assert_false(lf_automap_get_entrance(automap, where, &discovered));
	lf_automap_set_space(automap, "interior:1", geometry, entrance);
	g_assert_true(lf_automap_get_entrance(automap, where, &discovered));
	g_assert_false(discovered);
	g_assert_cmpfloat_with_epsilon(where[2], -30.0f, EPS);

	/* behind the wall (south of it), looking away: not in sight */
	lf_automap_scan(automap, behind_wall, 0.0f, 0.0f, NULL);
	g_assert_true(lf_automap_get_entrance(automap, NULL, &discovered));
	g_assert_false(discovered);

	lf_automap_scan(automap, near_eye, 0.0f, 0.0f, NULL);
	g_assert_true(lf_automap_get_entrance(automap, NULL, &discovered));
	g_assert_true(discovered);

	/* a known record keeps its entrance */
	lf_automap_set_space(automap, "interior:1", geometry, elsewhere);
	g_assert_true(lf_automap_get_entrance(automap, where, &discovered));
	g_assert_cmpfloat_with_epsilon(where[0], 0.0f, EPS);
	g_assert_true(discovered);
}

/* the first step scans at once, then 5 times a second */
static void
test_scan_rate(void)
{
	g_autoptr(LfAutomapGeometry) geometry = NULL;
	g_autoptr(LfAutomap) automap = NULL;
	const gfloat eye[3] = { 0.0f, 1.6f, -1.0f };

	geometry = corridor_automap_geometry();
	automap = lf_automap_new();
	lf_automap_set_space(automap, "dungeon:9,9", geometry, NULL);

	g_assert_cmpuint(lf_automap_step(automap, 0.01, eye, 180.0f, 0.0f, NULL), >, 0);
	/* turned round: nothing until 0.2 s have passed */
	g_assert_cmpuint(lf_automap_step(automap, 0.1, eye, 0.0f, 0.0f, NULL), ==, 0);
	g_assert_cmpuint(lf_automap_step(automap, 0.05, eye, 0.0f, 0.0f, NULL), ==, 0);
	g_assert_cmpuint(lf_automap_step(automap, 0.06, eye, 0.0f, 0.0f, NULL), >, 0);
	/* a non-finite delta never scans early */
	g_assert_cmpuint(lf_automap_step(automap, NAN, eye, 90.0f, 0.0f, NULL), ==, 0);
}

static void
test_notes(void)
{
	g_autoptr(LfAutomapGeometry) geometry = NULL;
	g_autoptr(LfAutomap) automap = NULL;
	const gfloat p1[3] = { 1.0f, 0.0f, -2.0f };
	const gfloat p2[3] = { 1.0f, 0.0f, -12.0f };
	const gfloat bad[3] = { INFINITY, 0.0f, 0.0f };
	gfloat where[3];
	guint first;
	guint second;
	guint id;

	geometry = corridor_automap_geometry();
	automap = lf_automap_new();
	g_assert_cmpuint(lf_automap_add_note(automap, p1, "no space"), ==, 0);

	lf_automap_set_space(automap, "dungeon:5,5", geometry, NULL);
	first = lf_automap_add_note(automap, p1, "Lever room");
	second = lf_automap_add_note(automap, p2, NULL);
	g_assert_cmpuint(first, ==, 1);
	g_assert_cmpuint(second, ==, 2);
	g_assert_cmpuint(lf_automap_add_note(automap, bad, "x"), ==, 0);
	g_assert_cmpuint(lf_automap_get_note_count(automap), ==, 2);
	g_assert_cmpstr(lf_automap_get_note(automap, 0, &id, where), ==, "Lever room");
	g_assert_cmpuint(id, ==, first);
	g_assert_cmpfloat_with_epsilon(where[2], -2.0f, EPS);
	g_assert_cmpstr(lf_automap_get_note(automap, 1, NULL, NULL), ==, "");
	g_assert_null(lf_automap_get_note(automap, 2, NULL, NULL));

	g_assert_cmpuint(lf_automap_find_note(automap, p1, 0.5f), ==, first);
	g_assert_cmpuint(lf_automap_find_note(automap, where, 0.0f), ==, first);
	g_assert_cmpuint(lf_automap_find_note(automap, bad, 1.0f), ==, 0);

	g_assert_true(lf_automap_edit_note(automap, second, "Trap"));
	g_assert_cmpstr(lf_automap_get_note(automap, 1, NULL, NULL), ==, "Trap");
	g_assert_false(lf_automap_edit_note(automap, 77, "x"));
	g_assert_true(lf_automap_remove_note(automap, first));
	g_assert_false(lf_automap_remove_note(automap, first));
	g_assert_cmpuint(lf_automap_get_note_count(automap), ==, 1);

	/* ids are never reused within a space */
	g_assert_cmpuint(lf_automap_add_note(automap, p1, "again"), ==, 3);

	/* notes belong to their space */
	lf_automap_set_space(automap, "dungeon:6,6", geometry, NULL);
	g_assert_cmpuint(lf_automap_get_note_count(automap), ==, 0);
	lf_automap_set_space(automap, "dungeon:5,5", geometry, NULL);
	g_assert_cmpuint(lf_automap_get_note_count(automap), ==, 2);
}

/* ------------------------------------------------------------------ */
/* memory and persistence                                              */
/* ------------------------------------------------------------------ */

static void
test_memory_limit(void)
{
	g_autoptr(LfAutomapGeometry) geometry = NULL;
	g_autoptr(LfAutomap) automap = NULL;

	geometry = corridor_automap_geometry();
	automap = lf_automap_new();
	g_assert_cmpuint(lf_automap_get_memory_limit(automap), ==, LF_AUTOMAP_DEFAULT_MEMORY);
	lf_automap_set_memory_limit(automap, 2);
	lf_automap_set_space(automap, "a", geometry, NULL);
	lf_automap_set_space(automap, "b", geometry, NULL);
	lf_automap_set_space(automap, "a", geometry, NULL);   /* a is now the newest */
	lf_automap_set_space(automap, "c", geometry, NULL);   /* b goes */
	g_assert_cmpuint(lf_automap_get_record_count(automap), ==, 2);
	g_assert_true(lf_automap_has_record(automap, "a"));
	g_assert_false(lf_automap_has_record(automap, "b"));
	g_assert_true(lf_automap_has_record(automap, "c"));

	/* the current record survives any limit */
	lf_automap_set_memory_limit(automap, 0);
	g_assert_cmpuint(lf_automap_get_memory_limit(automap), ==, 1);
	g_assert_cmpuint(lf_automap_get_record_count(automap), ==, 1);
	g_assert_true(lf_automap_has_record(automap, "c"));
	g_assert_false(lf_automap_has_record(automap, NULL));
}

/*
 * Save -> restore into a new automap -> the same geometry recalls the
 * reveal, the entrance and the notes; a geometry of another shape
 * starts over but keeps the notes.
 */
static void
test_persistence(void)
{
	g_autoptr(LfAutomapGeometry) geometry = NULL;
	g_autoptr(LfAutomapGeometry) other = NULL;
	g_autoptr(LfAutomap) automap = NULL;
	g_autoptr(LfAutomap) loaded = NULL;
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GError) error = NULL;
	const gfloat eye[3] = { 0.0f, 1.6f, -1.0f };
	const gfloat entrance[3] = { 0.0f, 0.0f, -4.0f };
	const gfloat note[3] = { 1.5f, 0.0f, -7.5f };
	gfloat where[3];
	gboolean discovered;
	guint revealed;
	guint i;

	geometry = corridor_automap_geometry();
	automap = lf_automap_new();
	lf_automap_set_memory_limit(automap, 7);
	lf_automap_set_space(automap, "dungeon:7,7", geometry, entrance);
	lf_automap_scan(automap, eye, 180.0f, 0.0f, NULL);
	revealed = lf_automap_get_revealed_count(automap);
	g_assert_cmpuint(revealed, >, 0);
	lf_automap_add_note(automap, note, "Säule");   /* UTF-8 survives */
	lf_automap_set_space(automap, "interior:1:2,3:4", geometry, NULL);
	lf_automap_set_space(automap, NULL, NULL, NULL);

	state = lf_automap_save_state(automap);
	g_assert_true(g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT));
	g_assert_false(g_variant_is_floating(state));

	loaded = lf_automap_new();
	g_assert_true(lf_automap_restore_state(loaded, state, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_automap_get_memory_limit(loaded), ==, 7);
	g_assert_cmpuint(lf_automap_get_record_count(loaded), ==, 2);
	g_assert_null(lf_automap_get_space_key(loaded));

	lf_automap_set_space(loaded, "dungeon:7,7", geometry, NULL);
	g_assert_cmpuint(lf_automap_get_revealed_count(loaded), ==, revealed);
	for (i = 0; i < lf_automap_geometry_get_segment_count(geometry); i++) {
		lf_automap_set_space(automap, "dungeon:7,7", geometry, NULL);
		g_assert_cmpint(lf_automap_is_revealed(loaded, i), ==, lf_automap_is_revealed(automap, i));
		/* nothing is visited after a load */
		g_assert_false(lf_automap_is_visited(loaded, i));
	}
	g_assert_true(lf_automap_get_entrance(loaded, where, &discovered));
	g_assert_true(discovered);
	g_assert_cmpfloat_with_epsilon(where[2], -4.0f, EPS);
	g_assert_cmpuint(lf_automap_get_note_count(loaded), ==, 1);
	g_assert_cmpstr(lf_automap_get_note(loaded, 0, NULL, where), ==, "Säule");
	g_assert_cmpfloat_with_epsilon(where[0], 1.5f, EPS);
	g_assert_cmpuint(lf_automap_add_note(loaded, note, "next"), ==, 2);

	/* restoring while inside: the current space recalls its record */
	{
		g_autoptr(LfAutomap) inside = NULL;

		inside = lf_automap_new();
		lf_automap_set_space(inside, "dungeon:7,7", geometry, NULL);
		g_assert_cmpuint(lf_automap_get_revealed_count(inside), ==, 0);
		g_assert_true(lf_automap_restore_state(inside, state, &error));
		g_assert_no_error(error);
		g_assert_cmpstr(lf_automap_get_space_key(inside), ==, "dungeon:7,7");
		g_assert_cmpuint(lf_automap_get_revealed_count(inside), ==, revealed);
	}

	/* another shape: the reveal starts over, the notes stay */
	other = lf_automap_geometry_new();
	{
		g_autoptr(LfCollisionGeometry) small = NULL;

		small = lf_collision_geometry_new();
		add_floor_quad(small, 0.0f, 0.0f, 1.0f, 1.0f, 0.0f);
		lf_automap_geometry_add_collision(other, small, LF_AUTOMAP_CELL_SIZE);
	}
	g_assert_true(lf_automap_restore_state(loaded, state, &error));
	lf_automap_set_space(loaded, "dungeon:7,7", other, NULL);
	g_assert_cmpuint(lf_automap_get_revealed_count(loaded), ==, 0);
	g_assert_cmpuint(lf_automap_get_note_count(loaded), ==, 1);
}

/* damaged states fail cleanly and leave the automap as it was */
static void
test_persistence_errors(void)
{
	g_autoptr(LfAutomapGeometry) geometry = NULL;
	g_autoptr(LfAutomap) automap = NULL;
	g_autoptr(GVariant) good = NULL;
	GVariant *bad;
	GVariantBuilder builder;
	GVariantBuilder spaces;
	GVariantBuilder notes;
	g_autoptr(GError) error = NULL;
	const gfloat eye[3] = { 0.0f, 1.6f, -1.0f };
	guint revealed;
	const guint8 short_bits[1] = { 0xff };

	geometry = corridor_automap_geometry();
	automap = lf_automap_new();
	lf_automap_set_space(automap, "dungeon:1,1", geometry, NULL);
	lf_automap_scan(automap, eye, 180.0f, 0.0f, NULL);
	revealed = lf_automap_get_revealed_count(automap);
	good = lf_automap_save_state(automap);

	/* not a dictionary */
	bad = g_variant_ref_sink(g_variant_new_uint32(3));
	g_assert_false(lf_automap_restore_state(automap, bad, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_variant_unref(bad);

	/* an unknown version */
	g_variant_builder_init(&builder, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add(&builder, "{sv}", "version", g_variant_new_uint32(99));
	bad = g_variant_ref_sink(g_variant_builder_end(&builder));
	g_assert_false(lf_automap_restore_state(automap, bad, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_variant_unref(bad);

	/* a bit set too short for its segment count */
	g_variant_builder_init(&spaces, G_VARIANT_TYPE("a(suuaybb(ddd)ua(uddds))"));
	g_variant_builder_init(&notes, G_VARIANT_TYPE("a(uddds)"));
	g_variant_builder_add(&spaces, "(suu@aybb(ddd)ua(uddds))", "dungeon:1,1", 10u, 40u,
	                      g_variant_new_fixed_array(G_VARIANT_TYPE_BYTE, short_bits, 1, 1),
	                      FALSE, FALSE, 0.0, 0.0, 0.0, 1u, &notes);
	g_variant_builder_init(&builder, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add(&builder, "{sv}", "version", g_variant_new_uint32(LF_AUTOMAP_STATE_VERSION));
	g_variant_builder_add(&builder, "{sv}", "spaces", g_variant_builder_end(&spaces));
	bad = g_variant_ref_sink(g_variant_builder_end(&builder));
	g_assert_false(lf_automap_restore_state(automap, bad, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_variant_unref(bad);

	/* a non-finite note position */
	g_variant_builder_init(&spaces, G_VARIANT_TYPE("a(suuaybb(ddd)ua(uddds))"));
	g_variant_builder_init(&notes, G_VARIANT_TYPE("a(uddds)"));
	g_variant_builder_add(&notes, "(uddds)", 1u, (gdouble)NAN, 0.0, 0.0, "x");
	g_variant_builder_add(&spaces, "(suu@aybb(ddd)ua(uddds))", "dungeon:1,1", 0u, 0u,
	                      g_variant_new_fixed_array(G_VARIANT_TYPE_BYTE, short_bits, 0, 1),
	                      FALSE, FALSE, 0.0, 0.0, 0.0, 1u, &notes);
	g_variant_builder_init(&builder, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add(&builder, "{sv}", "version", g_variant_new_uint32(LF_AUTOMAP_STATE_VERSION));
	g_variant_builder_add(&builder, "{sv}", "spaces", g_variant_builder_end(&spaces));
	bad = g_variant_ref_sink(g_variant_builder_end(&builder));
	g_assert_false(lf_automap_restore_state(automap, bad, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_variant_unref(bad);

	/* unchanged */
	g_assert_cmpstr(lf_automap_get_space_key(automap), ==, "dungeon:1,1");
	g_assert_cmpuint(lf_automap_get_revealed_count(automap), ==, revealed);
	g_assert_true(lf_automap_restore_state(automap, good, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_automap_get_revealed_count(automap), ==, revealed);
}

/* ------------------------------------------------------------------ */
/* view                                                                */
/* ------------------------------------------------------------------ */

static void
test_camera(void)
{
	g_autoptr(LfAutomapCamera) camera = NULL;
	const gfloat pivot[3] = { 10.0f, 2.0f, -5.0f };
	gfloat position[3];
	gfloat target[3];
	gfloat up[3];
	gfloat right[3];
	gfloat fovy;
	gfloat distance;

	camera = lf_automap_camera_new();
	g_assert_cmpint(lf_automap_camera_get_mode(camera), ==, LF_AUTOMAP_VIEW_TOP);
	lf_automap_camera_reset(camera, pivot);

	/* top: 150 m above, north (-Z) up, east (+X) right */
	lf_automap_camera_compute(camera, position, target, up, &fovy);
	g_assert_cmpfloat_with_epsilon(position[0], 10.0f, EPS);
	g_assert_cmpfloat_with_epsilon(position[1], 2.0f + LF_AUTOMAP_TOP_HEIGHT, EPS);
	g_assert_cmpfloat_with_epsilon(target[2], -5.0f, EPS);
	g_assert_cmpfloat_with_epsilon(up[2], -1.0f, EPS);
	g_assert_cmpfloat_with_epsilon(fovy, LF_AUTOMAP_TOP_FOV, EPS);
	lf_automap_camera_get_axes(camera, up, right);
	g_assert_cmpfloat_with_epsilon(right[0], 1.0f, EPS);

	/* rotation 90: west up, north right */
	lf_automap_camera_rotate(camera, 450.0f);
	g_assert_cmpfloat_with_epsilon(lf_automap_camera_get_rotation(camera), 90.0f, EPS);
	lf_automap_camera_get_axes(camera, up, right);
	g_assert_cmpfloat_with_epsilon(up[0], -1.0f, EPS);
	g_assert_cmpfloat_with_epsilon(right[2], -1.0f, EPS);
	lf_automap_camera_rotate(camera, -180.0f);
	g_assert_cmpfloat_with_epsilon(lf_automap_camera_get_rotation(camera), 270.0f, EPS);
	lf_automap_camera_rotate(camera, 90.0f);

	/* pan along the screen axes */
	lf_automap_camera_pan(camera, 3.0f, 2.0f);
	lf_automap_camera_get_pivot(camera, position);
	g_assert_cmpfloat_with_epsilon(position[0], 12.0f, EPS);
	g_assert_cmpfloat_with_epsilon(position[2], -8.0f, EPS);
	g_assert_cmpfloat_with_epsilon(position[1], 2.0f, EPS);

	/* zoom clamps, slice moves */
	lf_automap_camera_zoom(camera, 1000.0f);
	g_assert_cmpfloat_with_epsilon(lf_automap_camera_get_zoom(camera), LF_AUTOMAP_ZOOM_MAX, EPS);
	lf_automap_camera_zoom(camera, -1.0f);
	g_assert_cmpfloat_with_epsilon(lf_automap_camera_get_zoom(camera), LF_AUTOMAP_ZOOM_MAX, EPS);
	lf_automap_camera_zoom(camera, 0.0001f);
	g_assert_cmpfloat_with_epsilon(lf_automap_camera_get_zoom(camera), LF_AUTOMAP_ZOOM_MIN, EPS);
	g_assert_cmpfloat_with_epsilon(lf_automap_camera_get_slice_y(camera, 1.0f),
	                               1.0f + LF_AUTOMAP_SLICE_BIAS, EPS);
	lf_automap_camera_move_slice(camera, 3.0f);
	g_assert_cmpfloat_with_epsilon(lf_automap_camera_get_slice_bias(camera),
	                               3.0f + LF_AUTOMAP_SLICE_BIAS, EPS);

	/* 3D: behind (south of) the pivot at DFU's distance and elevation */
	lf_automap_camera_reset(camera, pivot);
	g_assert_cmpint(lf_automap_camera_toggle_mode(camera), ==, LF_AUTOMAP_VIEW_3D);
	lf_automap_camera_compute(camera, position, target, up, &fovy);
	g_assert_cmpfloat_with_epsilon(position[1] - pivot[1], LF_AUTOMAP_3D_HEIGHT, 1e-2f);
	g_assert_cmpfloat_with_epsilon(position[2] - pivot[2], LF_AUTOMAP_3D_BACK, 1e-2f);
	g_assert_cmpfloat_with_epsilon(up[1], 1.0f, EPS);
	g_assert_cmpfloat_with_epsilon(fovy, LF_AUTOMAP_3D_FOV, EPS);
	distance = sqrtf((position[1] - pivot[1]) * (position[1] - pivot[1]) +
	                 (position[2] - pivot[2]) * (position[2] - pivot[2]));
	lf_automap_camera_tilt(camera, 1000.0f);
	g_assert_cmpfloat_with_epsilon(lf_automap_camera_get_pitch(camera), 85.0f, EPS);
	lf_automap_camera_compute(camera, position, target, up, NULL);
	g_assert_cmpfloat_with_epsilon(sqrtf((position[1] - pivot[1]) * (position[1] - pivot[1]) +
	                                     (position[2] - pivot[2]) * (position[2] - pivot[2])),
	                               distance, 1e-2f);
	lf_automap_camera_set_mode(camera, LF_AUTOMAP_VIEW_TOP);
	g_assert_cmpint(lf_automap_camera_get_mode(camera), ==, LF_AUTOMAP_VIEW_TOP);
}

/* area of the triangles' horizontal projection (x, z) */
static gfloat
area_xz(
	const gfloat *triangles,
	guint         count
){
	gfloat total;
	guint i;

	total = 0.0f;
	for (i = 0; i < count; i++) {
		const gfloat *t;

		t = triangles + i * 9u;
		total += fabsf((t[3] - t[0]) * (t[8] - t[2]) - (t[6] - t[0]) * (t[5] - t[2])) * 0.5f;
	}
	return total;
}

static void
test_clip(void)
{
	/* a wall triangle from y 0 to y 4 over x 0 .. 4 */
	const gfloat wall[9] = { 0.0f, 0.0f, 0.0f, 4.0f, 0.0f, 0.0f, 0.0f, 4.0f, 0.0f };
	const gfloat low[9] = { 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f };
	gfloat out[18];
	guint n;
	guint i;

	g_assert_cmpuint(lf_automap_clip_below(low, 1.0f, out), ==, 1);
	g_assert_cmpmem(out, sizeof(low), low, sizeof(low));
	g_assert_cmpuint(lf_automap_clip_below(low, -0.5f, out), ==, 0);

	/* one corner above: a quad, two triangles, nothing above the plane */
	n = lf_automap_clip_below(wall, 2.0f, out);
	g_assert_cmpuint(n, ==, 2);
	for (i = 0; i < n * 3u; i++)
		g_assert_cmpfloat(out[i * 3u + 1u], <=, 2.0f + EPS);

	/* two corners above: one triangle */
	{
		const gfloat tall[9] = { 0.0f, 0.0f, 0.0f, 4.0f, 4.0f, 0.0f, 0.0f, 4.0f, 4.0f };

		n = lf_automap_clip_below(tall, 2.0f, out);
		g_assert_cmpuint(n, ==, 1);
		/* the kept corner and the two crossings at half the height */
		g_assert_cmpfloat_with_epsilon(area_xz(out, n), area_xz(tall, 1) * 0.25f, EPS);
	}
}

static void
test_colors(void)
{
	gfloat floor_rgba[4];
	gfloat deep[4];
	gfloat grey[4];
	gfloat wall[4];

	lf_automap_surface_color(LF_AUTOMAP_SURFACE_FLOOR, 1.0f, 1.0f, TRUE, floor_rgba);
	lf_automap_surface_color(LF_AUTOMAP_SURFACE_WALL, 1.0f, 1.0f, TRUE, wall);
	g_assert_cmpfloat(floor_rgba[3], ==, 1.0f);
	g_assert_true(floor_rgba[0] != wall[0]);

	/* 10 m below the slice: half the fade (0.5); 100 m: capped at 0.6 */
	lf_automap_surface_color(LF_AUTOMAP_SURFACE_FLOOR, -9.0f, 1.0f, TRUE, deep);
	g_assert_cmpfloat_with_epsilon(deep[0], floor_rgba[0] * 0.5f, EPS);
	lf_automap_surface_color(LF_AUTOMAP_SURFACE_FLOOR, -99.0f, 1.0f, TRUE, deep);
	g_assert_cmpfloat_with_epsilon(deep[0], floor_rgba[0] * 0.4f, EPS);

	/* not visited: grey of the same luminance */
	lf_automap_surface_color(LF_AUTOMAP_SURFACE_FLOOR, 1.0f, 1.0f, FALSE, grey);
	g_assert_cmpfloat_with_epsilon(grey[0], grey[1], EPS);
	g_assert_cmpfloat_with_epsilon(grey[1], grey[2], EPS);
	g_assert_cmpfloat_with_epsilon(grey[0],
	                               floor_rgba[0] * 0.3f + floor_rgba[1] * 0.59f + floor_rgba[2] * 0.11f,
	                               EPS);
}

/* ------------------------------------------------------------------ */
/* the town layout                                                     */
/* ------------------------------------------------------------------ */

/*
 * a synthetic RMB: lf_tb_rmb's one building at (@x, @z) with building
 * type @type and an automap square of byte @type + 1 at bytes (8..11,
 * 4..7), a ground flat byte at (0, 0) and an unknown byte at (63, 63)
 */
static LfRmbBlock *
town_block(
	guint8 type,
	gint32 x,
	gint32 z
){
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(GBytes) patched = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree guint8 *data = NULL;
	LfRmbBlock *block;
	gsize size;
	guint bx;
	guint by;

	bytes = lf_tb_rmb(1000, x, z, 0);
	data = (guint8 *)g_bytes_unref_to_data(g_bytes_ref(bytes), &size);
	data[RMB_BUILDING_DATA + RMB_TYPE_OFFSET] = type;
	for (by = 4; by < 8; by++) {
		for (bx = 8; bx < 12; bx++)
			data[RMB_AUTOMAP + by * 64 + bx] = (guint8)(type + 1);
	}
	data[RMB_AUTOMAP] = 0xfb;
	data[RMB_AUTOMAP + 63 * 64 + 63] = 200;
	patched = g_bytes_new_take(g_steal_pointer(&data), size);
	block = lf_rmb_block_new_from_bytes(patched, "TEST.RMB", &error);
	g_assert_no_error(error);
	return block;
}

static const guint8 *
pixel(
	GBytes *pixels,
	guint   width,
	guint   x,
	guint   y
){
	return (const guint8 *)g_bytes_get_data(pixels, NULL) + ((gsize)y * width + x) * 4u;
}

static void
test_type_colors(void)
{
	guint8 rgba[4];

	g_assert_true(lf_exterior_automap_type_color(15, FALSE, rgba));  /* temple */
	g_assert_cmpuint(rgba[0], ==, 69);
	g_assert_cmpuint(rgba[2], ==, 195);
	g_assert_true(lf_exterior_automap_type_color(12, FALSE, rgba));  /* guild hall */
	g_assert_cmpuint(rgba[1], ==, 125);
	g_assert_true(lf_exterior_automap_type_color(1, FALSE, rgba));   /* alchemist: shop */
	g_assert_cmpuint(rgba[0], ==, 190);
	g_assert_true(lf_exterior_automap_type_color(16, FALSE, rgba));  /* tavern */
	g_assert_cmpuint(rgba[1], ==, 117);
	g_assert_true(lf_exterior_automap_type_color(18, FALSE, rgba));  /* house */
	g_assert_cmpuint(rgba[0], ==, 69);
	g_assert_cmpuint(rgba[1], ==, 60);
	g_assert_false(lf_exterior_automap_type_color(0, FALSE, rgba));
	g_assert_cmpuint(rgba[3], ==, 0);
	g_assert_false(lf_exterior_automap_type_color(25, FALSE, rgba)); /* ship */
	g_assert_true(lf_exterior_automap_type_color(25, TRUE, rgba));
	g_assert_false(lf_exterior_automap_type_color(0xfb, TRUE, rgba)); /* ground flat */
	g_assert_true(lf_exterior_automap_type_color(200, FALSE, rgba)); /* unknown */
	g_assert_cmpuint(rgba[0], ==, 255);
	g_assert_cmpuint(rgba[2], ==, 200);

	g_assert_cmpstr(lf_exterior_automap_type_name(LF_BUILDING_TYPE_TAVERN), ==, "Tavern");
	g_assert_cmpstr(lf_exterior_automap_type_name(LF_BUILDING_TYPE_HOUSE2), ==, "Residence");
	g_assert_true(lf_exterior_automap_is_residence(LF_BUILDING_TYPE_HOUSE4));
	g_assert_false(lf_exterior_automap_is_residence(LF_BUILDING_TYPE_HOUSE5));
}

/*
 * A 2 x 2 town: tavern at (0, 0), temple at (1, 0), house at (0, 1),
 * nothing at (1, 1).  Block row 0 is drawn at the bottom.
 */
static void
test_layout(void)
{
	g_autoptr(LfExteriorAutomap) town = NULL;
	g_autoptr(LfRmbBlock) tavern = NULL;
	g_autoptr(LfRmbBlock) temple = NULL;
	g_autoptr(LfRmbBlock) house = NULL;
	g_autoptr(GBytes) pixels = NULL;
	g_autoptr(GBytes) all = NULL;
	g_autofree gchar *label = NULL;
	const LfExteriorAutomapBuilding *building;
	guint width;
	guint height;

	tavern = town_block(LF_BUILDING_TYPE_TAVERN, 1024, 2048);
	temple = town_block(LF_BUILDING_TYPE_TEMPLE, 0, 0);
	house = town_block(LF_BUILDING_TYPE_HOUSE1, 4096, 4096);

	town = lf_exterior_automap_new("Testburg", 2, 2);
	g_assert_cmpstr(lf_exterior_automap_get_location_name(town), ==, "Testburg");
	g_assert_true(lf_exterior_automap_set_block(town, 0, 0, tavern));
	g_assert_true(lf_exterior_automap_set_block(town, 1, 0, temple));
	g_assert_true(lf_exterior_automap_set_block(town, 0, 1, house));
	g_assert_false(lf_exterior_automap_set_block(town, 2, 0, house));
	g_assert_cmpuint(lf_exterior_automap_get_block_count(town), ==, 3);
	g_assert_true(lf_exterior_automap_get_block(town, 1, 0) == temple);
	g_assert_null(lf_exterior_automap_get_block(town, 1, 1));
	g_assert_null(lf_exterior_automap_get_block(town, 5, 5));
	lf_exterior_automap_get_image_size(town, &width, &height);
	g_assert_cmpuint(width, ==, 128);
	g_assert_cmpuint(height, ==, 128);

	/* pixels: block (0, 0) is the bottom-left square */
	pixels = lf_exterior_automap_render(town, FALSE);
	g_assert_cmpuint(g_bytes_get_size(pixels), ==, 128u * 128u * 4u);
	g_assert_cmpuint(pixel(pixels, width, 8, 64 + 4)[1], ==, 117);      /* tavern green */
	g_assert_cmpuint(pixel(pixels, width, 11, 64 + 7)[3], ==, 255);
	g_assert_cmpuint(pixel(pixels, width, 12, 64 + 7)[3], ==, 0);       /* beside it */
	g_assert_cmpuint(pixel(pixels, width, 64 + 8, 64 + 4)[2], ==, 195); /* temple blue */
	g_assert_cmpuint(pixel(pixels, width, 8, 4)[0], ==, 69);            /* house, top-left */
	g_assert_cmpuint(pixel(pixels, width, 64 + 8, 4)[3], ==, 0);        /* empty block */
	g_assert_cmpuint(pixel(pixels, width, 0, 64)[3], ==, 0);            /* ground flat */
	g_assert_cmpuint(pixel(pixels, width, 63, 127)[0], ==, 255);        /* unknown byte */
	all = lf_exterior_automap_render(town, TRUE);
	g_assert_cmpuint(pixel(all, width, 0, 64)[3], ==, 0);               /* still removed */

	/* buildings in block order with keys and plate anchors */
	g_assert_cmpuint(lf_exterior_automap_get_building_count(town), ==, 3);
	building = lf_exterior_automap_get_building(town, 0);
	g_assert_cmpint(building->building_type, ==, LF_BUILDING_TYPE_TAVERN);
	g_assert_cmpuint(building->key.block_x, ==, 0);
	g_assert_cmpuint(building->key.block_y, ==, 0);
	g_assert_cmpuint(building->key.record, ==, 0);
	g_assert_cmpuint(building->model_id, ==, 1000);
	g_assert_cmpfloat_with_epsilon(building->x, 16.0f, EPS);             /* 1024 / 64 */
	g_assert_cmpfloat_with_epsilon(building->y, 64.0f + 32.0f, EPS);     /* row 0 at the bottom */
	building = lf_exterior_automap_get_building(town, 1);
	g_assert_cmpint(building->building_type, ==, LF_BUILDING_TYPE_TEMPLE);
	g_assert_cmpfloat_with_epsilon(building->x, 64.0f, EPS);
	g_assert_cmpfloat_with_epsilon(building->y, 64.0f, EPS);
	building = lf_exterior_automap_get_building(town, 2);
	g_assert_cmpuint(building->key.block_y, ==, 1);
	g_assert_cmpfloat_with_epsilon(building->y, 64.0f, EPS);
	g_assert_null(lf_exterior_automap_get_building(town, 3));

	/* default labels: public buildings by type, residences none */
	label = lf_exterior_automap_get_building_label(town, 0);
	g_assert_cmpstr(label, ==, "Tavern");
	g_clear_pointer(&label, g_free);
	label = lf_exterior_automap_get_building_label(town, 1);
	g_assert_cmpstr(label, ==, "Temple");
	g_clear_pointer(&label, g_free);
	g_assert_null(lf_exterior_automap_get_building_label(town, 2));
	g_assert_null(lf_exterior_automap_get_building_label(town, 9));

	/* boxed copy */
	{
		g_autoptr(LfExteriorAutomapBuilding) copy = NULL;

		copy = lf_exterior_automap_building_copy(lf_exterior_automap_get_building(town, 0));
		g_assert_cmpint(copy->building_type, ==, LF_BUILDING_TYPE_TAVERN);
	}
}

static void
test_layout_coordinates(void)
{
	g_autoptr(LfExteriorAutomap) town = NULL;
	const gfloat origin[3] = { 100.0f, 5.0f, 200.0f };
	gfloat position[3];
	gfloat x;
	gfloat y;

	town = lf_exterior_automap_new(NULL, 3, 2);
	/* the origin is the south-west corner: bottom-left of the layout */
	lf_exterior_automap_engine_to_layout(town, origin, origin, &x, &y);
	g_assert_cmpfloat_with_epsilon(x, 0.0f, EPS);
	g_assert_cmpfloat_with_epsilon(y, 128.0f, EPS);
	/* one block east and one north: (64, 64) */
	position[0] = origin[0] + LF_RMB_SIDE;
	position[1] = 0.0f;
	position[2] = origin[2] - LF_RMB_SIDE;
	lf_exterior_automap_engine_to_layout(town, origin, position, &x, &y);
	g_assert_cmpfloat_with_epsilon(x, 64.0f, EPS);
	g_assert_cmpfloat_with_epsilon(y, 64.0f, EPS);

	/* yaw 180 faces -Z (north): straight up; yaw 90 faces +X (east) */
	g_assert_cmpfloat_with_epsilon(lf_exterior_automap_heading(180.0f), 0.0f, EPS);
	g_assert_cmpfloat_with_epsilon(lf_exterior_automap_heading(90.0f), 90.0f, EPS);
	g_assert_cmpfloat_with_epsilon(lf_exterior_automap_heading(0.0f), 180.0f, EPS);
	g_assert_cmpfloat_with_epsilon(lf_exterior_automap_heading(-90.0f), 270.0f, EPS);
	g_assert_cmpfloat_with_epsilon(lf_exterior_automap_heading(NAN), 0.0f, EPS);

	/* the view transform: pivot at the centre, scaled, turned clockwise */
	lf_exterior_automap_layout_to_view(10.0f, 10.0f, 2.0f, 0.0f, 13.0f, 10.0f, &x, &y);
	g_assert_cmpfloat_with_epsilon(x, 6.0f, EPS);
	g_assert_cmpfloat_with_epsilon(y, 0.0f, EPS);
	lf_exterior_automap_layout_to_view(10.0f, 10.0f, 2.0f, 90.0f, 13.0f, 10.0f, &x, &y);
	g_assert_cmpfloat_with_epsilon(x, 0.0f, EPS);
	g_assert_cmpfloat_with_epsilon(y, 6.0f, EPS);
}

/* a name provider returning "Building <record>" */
#define TEST_TYPE_PROVIDER (test_provider_get_type())
G_DECLARE_FINAL_TYPE(TestProvider, test_provider, TEST, PROVIDER, GObject)

struct _TestProvider {
	GObject parent_instance;
	guint   calls;
};

static gchar *
test_provider_get_building_name(
	LfAutomapNameProvider           *provider,
	LfExteriorAutomap               *automap,
	const LfExteriorAutomapBuilding *building
){
	(void)automap;
	TEST_PROVIDER(provider)->calls++;
	if (lf_exterior_automap_is_residence(building->building_type))
		return NULL;
	return g_strdup_printf("Building %u", building->key.record);
}

static void
test_provider_iface_init(LfAutomapNameProviderInterface *iface)
{
	iface->get_building_name = test_provider_get_building_name;
}

G_DEFINE_FINAL_TYPE_WITH_CODE(TestProvider, test_provider, G_TYPE_OBJECT,
	G_IMPLEMENT_INTERFACE(LF_TYPE_AUTOMAP_NAME_PROVIDER, test_provider_iface_init))

static void
test_provider_class_init(TestProviderClass *klass)
{
	(void)klass;
}

static void
test_provider_init(TestProvider *self)
{
	(void)self;
}

static void
test_name_provider(void)
{
	g_autoptr(LfExteriorAutomap) town = NULL;
	g_autoptr(LfRmbBlock) tavern = NULL;
	g_autoptr(LfRmbBlock) house = NULL;
	g_autoptr(TestProvider) provider = NULL;
	g_autofree gchar *label = NULL;

	tavern = town_block(LF_BUILDING_TYPE_TAVERN, 0, 0);
	house = town_block(LF_BUILDING_TYPE_HOUSE2, 0, 0);
	town = lf_exterior_automap_new("Testburg", 2, 1);
	lf_exterior_automap_set_block(town, 0, 0, tavern);
	lf_exterior_automap_set_block(town, 1, 0, house);

	provider = (TestProvider *)g_object_new(TEST_TYPE_PROVIDER, NULL);
	lf_exterior_automap_set_name_provider(town, LF_AUTOMAP_NAME_PROVIDER(provider));
	g_assert_true(lf_exterior_automap_get_name_provider(town) ==
	              LF_AUTOMAP_NAME_PROVIDER(provider));
	label = lf_exterior_automap_get_building_label(town, 0);
	g_assert_cmpstr(label, ==, "Building 0");
	g_assert_null(lf_exterior_automap_get_building_label(town, 1));
	g_assert_cmpuint(provider->calls, ==, 2);

	lf_exterior_automap_set_name_provider(town, NULL);
	g_clear_pointer(&label, g_free);
	label = lf_exterior_automap_get_building_label(town, 0);
	g_assert_cmpstr(label, ==, "Tavern");
}

/* the view widget's town state works detached (no manager, no GPU) */
static void
test_view_state(void)
{
	g_autoptr(LfUiAutomapView) view = NULL;
	g_autoptr(LfExteriorAutomap) town = NULL;
	g_autoptr(LfRmbBlock) tavern = NULL;
	const gfloat origin[3] = { 0.0f, 0.0f, 0.0f };
	gfloat px;
	gfloat py;
	gfloat scale;
	gfloat rotation;

	tavern = town_block(LF_BUILDING_TYPE_TAVERN, 0, 0);
	town = lf_exterior_automap_new("Testburg", 2, 2);
	lf_exterior_automap_set_block(town, 0, 0, tavern);

	view = (LfUiAutomapView *)g_object_new(LF_TYPE_UI_AUTOMAP_VIEW, NULL);
	g_assert_null(lf_ui_automap_view_get_exterior(view));
	lf_ui_automap_view_show_exterior(view, town, origin);
	g_assert_true(lf_ui_automap_view_get_exterior(view) == town);
	g_assert_cmpuint(lf_ui_automap_view_get_label_count(view), ==, 1);
	g_assert_false(lf_ui_automap_view_get_player_layout(view, NULL, NULL, NULL));

	/* without a session: the layout's centre, north up, scale 1 */
	lf_ui_automap_view_get_exterior_view(view, &px, &py, &scale, &rotation);
	g_assert_cmpfloat_with_epsilon(px, 64.0f, EPS);
	g_assert_cmpfloat_with_epsilon(py, 64.0f, EPS);
	g_assert_cmpfloat_with_epsilon(scale, 1.0f, EPS);
	g_assert_cmpfloat_with_epsilon(rotation, 0.0f, EPS);

	/* pan up moves the pivot north; at 90 degrees screen up is west */
	lf_ui_automap_view_zoom_exterior(view, 2.0f);
	lf_ui_automap_view_pan_exterior(view, 8.0f, 0.0f);
	lf_ui_automap_view_get_exterior_view(view, &px, &py, &scale, NULL);
	g_assert_cmpfloat_with_epsilon(scale, 2.0f, EPS);
	g_assert_cmpfloat_with_epsilon(py, 60.0f, EPS);
	lf_ui_automap_view_rotate_exterior(view, 90.0f);
	lf_ui_automap_view_pan_exterior(view, 8.0f, 0.0f);
	lf_ui_automap_view_get_exterior_view(view, &px, &py, NULL, &rotation);
	g_assert_cmpfloat_with_epsilon(rotation, 90.0f, EPS);
	g_assert_cmpfloat_with_epsilon(px, 60.0f, EPS);
	g_assert_cmpfloat_with_epsilon(py, 60.0f, EPS);
	/* consistent with the draw transform: the pivot shows at the centre */
	lf_exterior_automap_layout_to_view(px, py, scale, rotation, 60.0f, 56.0f, &px, &py);
	g_assert_cmpfloat_with_epsilon(px, 8.0f, EPS);   /* north is to the right */
	g_assert_cmpfloat_with_epsilon(py, 0.0f, EPS);

	lf_ui_automap_view_zoom_exterior(view, 1000.0f);
	lf_ui_automap_view_get_exterior_view(view, NULL, NULL, &scale, NULL);
	g_assert_cmpfloat_with_epsilon(scale, LF_UI_AUTOMAP_VIEW_EXTERIOR_ZOOM_MAX, EPS);
	lf_ui_automap_view_reset_exterior(view);
	lf_ui_automap_view_get_exterior_view(view, NULL, NULL, &scale, &rotation);
	g_assert_cmpfloat_with_epsilon(scale, 1.0f, EPS);
	g_assert_cmpfloat_with_epsilon(rotation, 0.0f, EPS);

	lf_ui_automap_view_set_show_all(view, TRUE);
	g_assert_true(lf_ui_automap_view_get_show_all(view));
	g_assert_nonnull(lf_ui_automap_view_get_renderer(view));
	lf_ui_automap_view_clear(view);
	g_assert_null(lf_ui_automap_view_get_exterior(view));
	g_assert_cmpuint(lf_ui_automap_view_get_label_count(view), ==, 0);
}

/* ------------------------------------------------------------------ */
/* with a session: the fixture world                                   */
/* ------------------------------------------------------------------ */

typedef struct {
	LfTsWorld    world;
	LfSession   *session;
	LfAutomap   *automap;
	LfUiManager *ui;
	GPtrArray   *events;
} Play;

static void
on_ui_event(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	Play *t;
	const gchar *event;
	const gchar *window;

	(void)frame;
	(void)slot;
	t = (Play *)user_data;
	event = lf_hook_event_get_string(args, "event");
	window = lf_hook_event_get_string(args, "window");
	g_ptr_array_add(t->events, g_strdup_printf("%s:%s", event != NULL ? event : "?",
	                                           window != NULL ? window : "?"));
}

static void
play_setup(
	Play          *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfUiFrame *listener;

	(void)data;
	lf_ts_world_setup(&t->world);
	t->session = lf_ts_world_new_session(&t->world);
	t->automap = lf_automap_new();
	lf_automap_attach(t->automap, t->session);
	t->ui = lf_ui_manager_new(t->world.config, t->world.hooks);
	t->events = g_ptr_array_new_with_free_func(g_free);
	listener = lf_ui_manager_create_frame(t->ui, "Frame", "TestListener", NULL, NULL, &error);
	g_assert_no_error(error);
	lf_ui_frame_set_script(listener, LF_UI_SCRIPT_ON_EVENT, on_ui_event, t, NULL);
	lf_ui_frame_register_event(listener, "WINDOW_OPENED");
	lf_ui_frame_register_event(listener, "WINDOW_CLOSED");
}

static void
play_teardown(
	Play          *t,
	gconstpointer  data
){
	(void)data;
	g_clear_object(&t->ui);
	g_clear_object(&t->automap);
	g_clear_object(&t->session);
	g_ptr_array_unref(t->events);
	lf_ts_world_teardown(&t->world);
}

static LfLocation *
find_location(
	Play        *t,
	const gchar *name
){
	g_autoptr(GError) error = NULL;
	LfMapsFile *maps;
	LfLocation *location;
	guint r;
	guint l;

	maps = lf_world_get_maps(lf_session_get_world(t->session));
	g_assert_true(lf_maps_file_find_location(maps, NULL, name, &r, &l, &error));
	location = lf_maps_file_get_location(maps, r, l, &error);
	g_assert_no_error(error);
	return location;
}

static void
enter_dungeon(Play *t)
{
	g_autoptr(LfLocation) location = NULL;
	g_autoptr(GError) error = NULL;

	location = find_location(t, LF_TS_DUNGEON_NAME);
	g_assert_true(lf_world_enter_dungeon(lf_session_get_world(t->session), location, FALSE,
	                                     &error));
	g_assert_no_error(error);
}

static void
enter_town(Play *t)
{
	g_autoptr(GError) error = NULL;

	g_assert_true(lf_world_teleport_map_pixel(lf_session_get_world(t->session), LF_TS_TOWN_X,
	                                          LF_TS_TOWN_Y, LF_ARRIVAL_ORIGIN, &error));
	g_assert_no_error(error);
}

/* the automap follows the world: dungeon geometry, then nothing outside */
static void
test_session_follow(
	Play          *t,
	gconstpointer  data
){
	g_autofree gchar *key = NULL;
	LfAutomapGeometry *geometry;
	gfloat entrance[3];
	gfloat feet[3];

	(void)data;
	g_assert_null(lf_automap_get_space_key(t->automap));
	enter_dungeon(t);
	key = lf_world_get_space_key(lf_session_get_world(t->session));
	g_assert_cmpstr(lf_automap_get_space_key(t->automap), ==, key);
	geometry = lf_automap_get_geometry(t->automap);
	g_assert_nonnull(geometry);
	g_assert_cmpuint(lf_automap_geometry_get_triangle_count(geometry), >, 0);
	g_assert_cmpuint(lf_automap_geometry_get_segment_count(geometry), >, 0);
	g_assert_true(lf_automap_get_entrance(t->automap, entrance, NULL));

	/* the fixture's floor pieces are 25 cm quads at the block origins:
	 * standing on the one of block (0, 0), an update reveals it */
	feet[0] = 0.12f;
	feet[1] = 0.0f;
	feet[2] = -0.12f;
	lf_session_teleport_player(t->session, feet);
	lf_automap_update(t->automap, t->session, 1.0);
	g_assert_cmpuint(lf_automap_get_revealed_count(t->automap), ==, 1);
	/* nothing more to find from here */
	g_assert_cmpuint(lf_automap_update(t->automap, t->session, 1.0), ==, 0);
	g_test_message("fixture dungeon: %u triangles, %u segments, %u revealed",
	               lf_automap_geometry_get_triangle_count(geometry),
	               lf_automap_geometry_get_segment_count(geometry),
	               lf_automap_get_revealed_count(t->automap));

	enter_town(t);
	g_assert_null(lf_automap_get_space_key(t->automap));
	g_assert_null(lf_automap_get_geometry(t->automap));
	g_assert_cmpuint(lf_automap_update(t->automap, t->session, 1.0), ==, 0);
	g_assert_true(lf_automap_has_record(t->automap, key));
}

static gboolean
has_event(
	Play        *t,
	const gchar *wanted
){
	guint i;

	for (i = 0; i < t->events->len; i++) {
		if (g_strcmp0(g_ptr_array_index(t->events, i), wanted) == 0)
			return TRUE;
	}
	return FALSE;
}

static const gchar *
text_of(
	Play        *t,
	const gchar *name
){
	LfUiFrame *frame;

	frame = lf_ui_manager_get_frame(t->ui, name);
	g_assert_nonnull(frame);
	return lf_ui_font_string_get_text(LF_UI_FONT_STRING(frame));
}

/* the dungeon window: open, buttons, keys, notes, close */
static void
test_window(
	Play          *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfAutomapCamera *camera;
	LfUiFrame *root;
	gfloat pivot[3];
	gfloat feet[3];
	static const gchar *const parts[] = {
		"AutomapWindowArt", "AutomapWindowView", "AutomapWindowGrid", "AutomapWindowForward",
		"AutomapWindowBackward", "AutomapWindowLeft", "AutomapWindowRight",
		"AutomapWindowRotateLeft", "AutomapWindowRotateRight", "AutomapWindowUpstairs",
		"AutomapWindowDownstairs", "AutomapWindowExit", "AutomapWindowCompass",
		"AutomapWindowStatus", "AutomapWindowNotePrompt", "AutomapWindowNotePromptText",
		"AutomapWindowGridArt"
	};
	guint i;

	(void)data;
	root = lf_ui_automap_window_create(t->ui, t->session, t->automap, &error);
	g_assert_no_error(error);
	g_assert_nonnull(root);
	for (i = 0; i < G_N_ELEMENTS(parts); i++)
		g_assert_nonnull(lf_ui_manager_get_frame(t->ui, parts[i]));
	g_assert_null(lf_ui_automap_window_create(t->ui, t->session, t->automap, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_FAILED);
	g_clear_error(&error);

	/* outside a dungeon there is nothing to open */
	g_assert_false(lf_ui_automap_window_open(t->ui));
	g_assert_false(lf_ui_automap_toggle(t->ui));

	enter_dungeon(t);
	lf_automap_update(t->automap, t->session, 1.0);
	g_assert_true(lf_ui_automap_toggle(t->ui));
	g_assert_true(lf_ui_automap_window_is_open(t->ui));
	g_assert_true(lf_ui_manager_get_focus(t->ui) == root);
	g_assert_true(has_event(t, "WINDOW_OPENED:automap"));
	g_assert_true(g_str_has_suffix(text_of(t, "AutomapWindowStatus"), "0 notes"));

	/* the view starts on the player's eye */
	camera = lf_ui_automap_window_get_camera(t->ui);
	lf_session_get_player_position(t->session, feet);
	lf_automap_camera_get_pivot(camera, pivot);
	g_assert_cmpfloat_with_epsilon(pivot[0], feet[0], EPS);
	g_assert_cmpfloat(pivot[1], >, feet[1]);

	/* buttons */
	g_assert_true(lf_ui_automap_window_click(t->ui, "Grid"));
	g_assert_cmpint(lf_automap_camera_get_mode(camera), ==, LF_AUTOMAP_VIEW_3D);
	g_assert_true(lf_ui_frame_is_shown(lf_ui_manager_get_frame(t->ui, "AutomapWindowGridArt")));
	g_assert_cmpstr(lf_ui_texture_get_source(LF_UI_TEXTURE(
		lf_ui_manager_get_frame(t->ui, "AutomapWindowArt"))), ==, LF_UI_AUTOMAP_ART);
	g_assert_true(lf_ui_automap_window_click(t->ui, "RotateRight"));
	g_assert_cmpfloat_with_epsilon(lf_automap_camera_get_rotation(camera),
	                               LF_UI_AUTOMAP_ROTATE_STEP, EPS);
	g_assert_true(lf_ui_automap_window_click(t->ui, "Downstairs"));
	g_assert_cmpfloat_with_epsilon(lf_automap_camera_get_slice_bias(camera),
	                               LF_AUTOMAP_SLICE_BIAS - LF_UI_AUTOMAP_SLICE_STEP, EPS);
	g_assert_true(lf_ui_automap_window_click(t->ui, "Forward"));
	lf_automap_camera_get_pivot(camera, pivot);
	g_assert_false(fabsf(pivot[0] - feet[0]) < EPS && fabsf(pivot[2] - feet[2]) < EPS);
	g_assert_true(lf_ui_automap_window_click(t->ui, "Compass"));
	lf_automap_camera_get_pivot(camera, pivot);
	g_assert_cmpfloat_with_epsilon(pivot[2], feet[2], EPS);
	g_assert_cmpfloat_with_epsilon(lf_automap_camera_get_rotation(camera), 0.0f, EPS);
	g_assert_false(lf_ui_automap_window_click(t->ui, "Nonsense"));

	/* keys through the manager (the root has the focus) */
	g_assert_true(lf_ui_manager_key(t->ui, "e", TRUE));
	g_assert_cmpfloat_with_epsilon(lf_automap_camera_get_rotation(camera),
	                               LF_UI_AUTOMAP_ROTATE_STEP, EPS);
	g_assert_true(lf_ui_automap_window_handle_key(t->ui, "-"));
	g_assert_cmpfloat_with_epsilon(lf_automap_camera_get_zoom(camera), LF_UI_AUTOMAP_ZOOM_STEP, EPS);
	g_assert_false(lf_ui_automap_window_handle_key(t->ui, "z"));

	/* a note at the player: n, type, Enter */
	g_assert_true(lf_ui_automap_window_handle_key(t->ui, "n"));
	g_assert_true(lf_ui_frame_is_shown(lf_ui_manager_get_frame(t->ui, "AutomapWindowNotePrompt")));
	lf_ui_automap_window_handle_key(t->ui, "H");
	lf_ui_automap_window_handle_key(t->ui, "i");
	lf_ui_automap_window_handle_key(t->ui, "x");
	lf_ui_automap_window_handle_key(t->ui, "Backspace");
	g_assert_cmpstr(text_of(t, "AutomapWindowNotePromptText"), ==, "Hi_");
	g_assert_false(lf_ui_automap_window_click(t->ui, "Grid"));   /* the prompt is modal */
	lf_ui_automap_window_handle_key(t->ui, "Enter");
	g_assert_false(lf_ui_frame_is_shown(lf_ui_manager_get_frame(t->ui, "AutomapWindowNotePrompt")));
	g_assert_cmpuint(lf_automap_get_note_count(t->automap), ==, 1);
	g_assert_cmpstr(lf_automap_get_note(t->automap, 0, NULL, NULL), ==, "Hi");
	g_assert_cmpstr(text_of(t, "AutomapWindowStatus"), ==, "Note: Hi");

	/* n again edits the note nearby; Escape drops the edit */
	lf_ui_automap_window_handle_key(t->ui, "n");
	g_assert_cmpstr(text_of(t, "AutomapWindowNotePromptText"), ==, "Hi_");
	lf_ui_automap_window_handle_key(t->ui, "!");
	lf_ui_automap_window_handle_key(t->ui, "Enter");
	g_assert_cmpuint(lf_automap_get_note_count(t->automap), ==, 1);
	g_assert_cmpstr(lf_automap_get_note(t->automap, 0, NULL, NULL), ==, "Hi!");
	lf_ui_automap_window_handle_key(t->ui, "n");
	lf_ui_automap_window_handle_key(t->ui, "Escape");
	g_assert_true(lf_ui_automap_window_is_open(t->ui));
	lf_ui_automap_window_handle_key(t->ui, "x");
	g_assert_cmpuint(lf_automap_get_note_count(t->automap), ==, 0);

	/* m (the automap key) and Exit close */
	g_assert_true(lf_ui_automap_window_handle_key(t->ui, "m"));
	g_assert_false(lf_ui_automap_window_is_open(t->ui));
	g_assert_null(lf_ui_manager_get_focus(t->ui));
	g_assert_true(has_event(t, "WINDOW_CLOSED:automap"));
	g_assert_false(lf_ui_automap_window_handle_key(t->ui, "w"));
	g_assert_true(lf_ui_automap_window_open(t->ui));
	g_assert_true(lf_ui_automap_window_click(t->ui, "Exit"));
	g_assert_false(lf_ui_automap_window_close(t->ui));
}

/* the town window: the fixture town's layout, buttons, toggle */
static void
test_exterior_window(
	Play          *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfExteriorAutomap *town;
	LfUiAutomapView *view;
	LfUiFrame *root;
	gfloat px;
	gfloat py;
	gfloat ppx;
	gfloat ppy;
	gfloat scale;
	gfloat fit;
	gfloat rotation;
	guint image_w;
	guint image_h;
	guint width;
	guint height;

	(void)data;
	root = lf_ui_exterior_automap_window_create(t->ui, t->session, &error);
	g_assert_no_error(error);
	g_assert_nonnull(root);
	g_assert_nonnull(lf_ui_manager_get_frame(t->ui, "ExteriorAutomapWindowCaption"));
	g_assert_nonnull(lf_ui_manager_get_frame(t->ui, "ExteriorAutomapWindowTavernColor"));
	g_assert_nonnull(lf_ui_manager_get_frame(t->ui, "ExteriorAutomapWindowView"));
	g_assert_null(lf_ui_exterior_automap_window_create(t->ui, t->session, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_FAILED);
	g_clear_error(&error);
	view = lf_ui_exterior_automap_window_get_view(t->ui);
	g_assert_nonnull(view);

	/* no town before the exterior */
	g_assert_false(lf_ui_exterior_automap_window_open(t->ui));

	enter_town(t);
	g_assert_true(lf_ui_automap_toggle(t->ui));
	g_assert_true(lf_ui_exterior_automap_window_is_open(t->ui));
	g_assert_true(has_event(t, "WINDOW_OPENED:exterior-automap"));
	g_assert_cmpstr(text_of(t, "ExteriorAutomapWindowLocation"), ==, LF_TS_TOWN_NAME);

	/* the fixture town: every block has one building (type 0, an alchemist) */
	town = lf_ui_exterior_automap_window_get_automap(t->ui);
	g_assert_nonnull(town);
	{
		g_autoptr(LfLocation) location = NULL;

		location = find_location(t, LF_TS_TOWN_NAME);
		lf_exterior_automap_get_size(town, &width, &height);
		g_assert_cmpuint(width, ==, lf_location_get_width(location));
		g_assert_cmpuint(height, ==, lf_location_get_height(location));
		g_assert_cmpuint(lf_exterior_automap_get_block_count(town), ==, width * height);
		g_assert_cmpuint(lf_exterior_automap_get_building_count(town), ==, width * height);
	}
	g_assert_cmpuint(lf_ui_automap_view_get_label_count(view), ==, width * height);

	/* the player stands on the layout; the view is centred on the town
	 * (M7 polish), scaled to fit the view; p focuses on the player */
	g_assert_true(lf_ui_automap_view_get_player_layout(view, &ppx, &ppy, NULL));
	g_assert_cmpfloat(ppx, >=, 0.0f);
	g_assert_cmpfloat(ppx, <=, (gfloat)(width * LF_EXTERIOR_AUTOMAP_BLOCK_PIXELS));
	g_assert_cmpfloat(ppy, >=, -1.0f);
	g_assert_cmpfloat(ppy, <=, (gfloat)(height * LF_EXTERIOR_AUTOMAP_BLOCK_PIXELS) + 8.0f);
	lf_exterior_automap_get_image_size(town, &image_w, &image_h);
	lf_ui_automap_view_get_exterior_view(view, &px, &py, &fit, &rotation);
	g_assert_cmpfloat_with_epsilon(px, (gfloat)image_w * 0.5f, EPS);
	g_assert_cmpfloat_with_epsilon(py, (gfloat)image_h * 0.5f, EPS);
	g_assert_cmpfloat(fit * (gfloat)image_h, <=, 169.0f + EPS);
	g_assert_true(lf_ui_exterior_automap_window_handle_key(t->ui, "p"));
	lf_ui_automap_view_get_exterior_view(view, &px, &py, &scale, NULL);
	g_assert_cmpfloat_with_epsilon(px, ppx, EPS);
	g_assert_cmpfloat_with_epsilon(py, ppy, EPS);
	g_assert_cmpfloat_with_epsilon(scale, fit, EPS);

	/* buttons */
	g_assert_true(lf_ui_exterior_automap_window_click(t->ui, "Upstairs"));
	lf_ui_automap_view_get_exterior_view(view, NULL, NULL, &scale, NULL);
	g_assert_cmpfloat(scale, >, fit);
	g_assert_true(lf_ui_exterior_automap_window_click(t->ui, "RotateLeft"));
	lf_ui_automap_view_get_exterior_view(view, NULL, NULL, NULL, &rotation);
	g_assert_cmpfloat_with_epsilon(rotation, 345.0f, EPS);
	g_assert_true(lf_ui_exterior_automap_window_click(t->ui, "Grid"));
	g_assert_true(lf_ui_automap_view_get_show_all(view));
	g_assert_true(lf_ui_exterior_automap_window_handle_key(t->ui, "h"));
	lf_ui_automap_view_get_exterior_view(view, &px, NULL, &scale, &rotation);
	g_assert_cmpfloat_with_epsilon(scale, fit, EPS);
	g_assert_cmpfloat_with_epsilon(px, (gfloat)image_w * 0.5f, EPS);
	g_assert_cmpfloat_with_epsilon(rotation, 0.0f, EPS);
	g_assert_false(lf_ui_exterior_automap_window_click(t->ui, "Nope"));

	/* a provider renames the plates of the town shown */
	{
		g_autoptr(TestProvider) provider = NULL;

		provider = (TestProvider *)g_object_new(TEST_TYPE_PROVIDER, NULL);
		lf_ui_exterior_automap_window_set_name_provider(t->ui, LF_AUTOMAP_NAME_PROVIDER(provider));
		g_assert_cmpuint(provider->calls, ==, width * height);
		lf_ui_exterior_automap_window_set_name_provider(t->ui, NULL);
	}

	/* the same town is not read again */
	g_assert_true(lf_ui_automap_toggle(t->ui));
	g_assert_false(lf_ui_exterior_automap_window_is_open(t->ui));
	g_assert_true(lf_ui_exterior_automap_window_open(t->ui));
	g_assert_true(lf_ui_exterior_automap_window_get_automap(t->ui) == town);
	g_assert_true(lf_ui_exterior_automap_window_handle_key(t->ui, "Escape"));
	g_assert_false(lf_ui_exterior_automap_window_is_open(t->ui));
	g_assert_true(has_event(t, "WINDOW_CLOSED:exterior-automap"));

	/* inside, the exterior window refuses */
	enter_dungeon(t);
	g_assert_false(lf_ui_exterior_automap_window_open(t->ui));
}

/* a missing block fails the town layout cleanly */
static void
test_layout_for_location(
	Play          *t,
	gconstpointer  data
){
	g_autoptr(LfLocation) location = NULL;
	g_autoptr(LfExteriorAutomap) town = NULL;
	g_autoptr(GError) error = NULL;
	LfBlocksFile *blocks;

	(void)data;
	blocks = lf_world_get_blocks(lf_session_get_world(t->session));
	location = find_location(t, LF_TS_TOWN_NAME);
	town = lf_exterior_automap_new_for_location(blocks, location, &error);
	g_assert_no_error(error);
	g_assert_cmpstr(lf_exterior_automap_get_location_name(town), ==, LF_TS_TOWN_NAME);
	g_assert_cmpuint(lf_exterior_automap_get_block_count(town), ==,
	                 lf_location_get_width(location) * lf_location_get_height(location));
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/automap/geometry/classify", test_classify);
	g_test_add_func("/automap/geometry/segmentation", test_segmentation);
	g_test_add_func("/automap/geometry/explicit", test_explicit_segments);
	g_test_add_func("/automap/reveal/view", test_reveal);
	g_test_add_func("/automap/reveal/occluders", test_occluders);
	g_test_add_func("/automap/reveal/entrance", test_entrance);
	g_test_add_func("/automap/reveal/scan-rate", test_scan_rate);
	g_test_add_func("/automap/notes", test_notes);
	g_test_add_func("/automap/memory-limit", test_memory_limit);
	g_test_add_func("/automap/persistence/round-trip", test_persistence);
	g_test_add_func("/automap/persistence/errors", test_persistence_errors);
	g_test_add_func("/automap/view/camera", test_camera);
	g_test_add_func("/automap/view/clip", test_clip);
	g_test_add_func("/automap/view/colors", test_colors);
	g_test_add_func("/automap/exterior/colors", test_type_colors);
	g_test_add_func("/automap/exterior/layout", test_layout);
	g_test_add_func("/automap/exterior/coordinates", test_layout_coordinates);
	g_test_add_func("/automap/exterior/name-provider", test_name_provider);
	g_test_add_func("/automap/exterior/view-state", test_view_state);
	g_test_add("/automap/session/follow", Play, NULL, play_setup, test_session_follow,
	           play_teardown);
	g_test_add("/automap/session/layout", Play, NULL, play_setup, test_layout_for_location,
	           play_teardown);
	g_test_add("/automap/window/dungeon", Play, NULL, play_setup, test_window, play_teardown);
	g_test_add("/automap/window/exterior", Play, NULL, play_setup, test_exterior_window,
	           play_teardown);

	return g_test_run();
}
