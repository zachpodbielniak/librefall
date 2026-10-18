/*
 * lf-game-gates.c - Oblivion gates in the game window (M13, U13.4)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Procedural, no art of anyone's: in the street the open gate's portal
 * (docs/events/gates.org) is a burning oval ring turned to the camera,
 * its inside a pulsing veil of fire, between two dark pillars, with a
 * tall red column of light (libregnum's LrgBeacon) that shows it from
 * afar; in its plane the sigil stone is a floating ember ringed by a
 * slow halo.  The plane's red look is the colour grade's
 * (lf_gates_apply_look(), lf-game-look.c).
 */

#include "lf-game-private.h"

#include <libregnum.h>
#include <math.h>

/* ring segments of the portal and the halo */
#define RING_SEGMENTS (28)

/* the column of light over a gate: the blood red of its fire */
#define GATE_R (230)
#define GATE_G (40)
#define GATE_B (20)

/* draws what raylib's batch holds (graylib's scissor end does it) */
static void
flush_batch(void)
{
	grl_draw_end_scissor_mode();
}

/* a point of an upright ring: @centre + @right * x + up * y */
static void
ring_point(
	const gfloat *centre,
	const gfloat *right,
	gfloat        x,
	gfloat        y,
	GrlVector3   *out
){
	out->x = centre[0] + right[0] * x;
	out->y = centre[1] + y;
	out->z = centre[2] + right[2] * x;
}

/*
 * draw_ring:
 * An upright oval band between radii @inner and @outer (times @rx
 * across and @ry up), as quads of two triangles, drawn from both sides.
 */
static void
draw_ring(
	const gfloat   *centre,
	const gfloat   *right,
	gfloat          rx,
	gfloat          ry,
	gfloat          inner,
	gfloat          outer,
	const GrlColor *colour
){
	guint i;

	for (i = 0; i < RING_SEGMENTS; i++) {
		GrlVector3 a;
		GrlVector3 b;
		GrlVector3 c;
		GrlVector3 d;
		gfloat t0;
		gfloat t1;

		t0 = (gfloat)i * 2.0f * (gfloat)G_PI / (gfloat)RING_SEGMENTS;
		t1 = (gfloat)(i + 1) * 2.0f * (gfloat)G_PI / (gfloat)RING_SEGMENTS;
		ring_point(centre, right, cosf(t0) * rx * outer, sinf(t0) * ry * outer, &a);
		ring_point(centre, right, cosf(t1) * rx * outer, sinf(t1) * ry * outer, &b);
		ring_point(centre, right, cosf(t1) * rx * inner, sinf(t1) * ry * inner, &c);
		ring_point(centre, right, cosf(t0) * rx * inner, sinf(t0) * ry * inner, &d);
		grl_draw_triangle_3d(&a, &b, &c, colour);
		grl_draw_triangle_3d(&a, &c, &d, colour);
		grl_draw_triangle_3d(&a, &c, &b, colour);
		grl_draw_triangle_3d(&a, &d, &c, colour);
	}
}

/* the camera's right in the ground plane, seen from @eye towards @at */
static void
camera_right(
	const gfloat *eye,
	const gfloat *at,
	gfloat       *right
){
	gfloat dx;
	gfloat dz;
	gfloat length;

	dx = at[0] - eye[0];
	dz = at[2] - eye[2];
	length = sqrtf(dx * dx + dz * dz);
	if (length < 1e-3f) {
		right[0] = 1.0f;
		right[2] = 0.0f;
	} else {
		right[0] = -dz / length;
		right[2] = dx / length;
	}
	right[1] = 0.0f;
}

/* the portal at @foot, its fire moving with @time */
static void
draw_portal(
	const gfloat *eye,
	const gfloat *foot,
	gdouble       time
){
	GrlColor rim = { 120, 14, 8, 255 };
	GrlColor flame = { 255, 96, 16, 210 };
	GrlColor veil = { 255, 60, 10, 120 };
	GrlColor core = { 255, 190, 60, 90 };
	GrlColor pillar = { 34, 12, 10, 255 };
	GrlVector3 base;
	gfloat centre[3];
	gfloat right[3];
	gfloat rx;
	gfloat ry;
	gfloat pulse;

	rx = LF_GATES_PORTAL_RADIUS;
	ry = LF_GATES_PORTAL_HEIGHT * 0.5f;
	centre[0] = foot[0];
	centre[1] = foot[1] + ry;
	centre[2] = foot[2];
	camera_right(eye, centre, right);
	pulse = 0.5f + 0.5f * (gfloat)sin(time * 3.1);

	/* the pillars: dark stone either side */
	base.x = foot[0] - right[0] * (rx + 0.45f);
	base.y = foot[1];
	base.z = foot[2] - right[2] * (rx + 0.45f);
	grl_draw_cylinder(&base, 0.35f, 0.25f, LF_GATES_PORTAL_HEIGHT + 0.6f, 6, &pillar);
	base.x = foot[0] + right[0] * (rx + 0.45f);
	base.z = foot[2] + right[2] * (rx + 0.45f);
	grl_draw_cylinder(&base, 0.35f, 0.25f, LF_GATES_PORTAL_HEIGHT + 0.6f, 6, &pillar);

	/* the burning rim, then the veil inside it, blended */
	draw_ring(centre, right, rx, ry, 0.86f, 1.0f, &rim);
	grl_draw_begin_blend_mode(GRL_BLEND_ALPHA);
	flush_batch();
	grl_rlgl_disable_depth_mask();
	draw_ring(centre, right, rx, ry, 0.74f, 0.9f + 0.04f * pulse, &flame);
	draw_ring(centre, right, rx, ry, 0.0f, 0.78f, &veil);
	draw_ring(centre, right, rx, ry, 0.0f, 0.3f + 0.15f * pulse, &core);
	flush_batch();
	grl_rlgl_enable_depth_mask();
	grl_draw_end_blend_mode();
}

/* the sigil stone at @centre: an ember and its halo */
static void
draw_sigil(
	const gfloat *eye,
	const gfloat *centre,
	gdouble       time
){
	GrlColor ember = { 255, 120, 30, 255 };
	GrlColor glow = { 255, 70, 20, 110 };
	GrlColor halo = { 255, 160, 60, 150 };
	GrlVector3 at;
	gfloat right[3];
	gfloat point[3];
	gfloat bob;

	bob = 0.12f * (gfloat)sin(time * 1.7);
	point[0] = centre[0];
	point[1] = centre[1] + bob;
	point[2] = centre[2];
	at.x = point[0];
	at.y = point[1];
	at.z = point[2];
	grl_draw_sphere(&at, 0.22f, &ember);
	camera_right(eye, point, right);
	grl_draw_begin_blend_mode(GRL_BLEND_ALPHA);
	flush_batch();
	grl_rlgl_disable_depth_mask();
	grl_draw_sphere(&at, 0.42f + 0.05f * (gfloat)sin(time * 4.0), &glow);
	draw_ring(point, right, 0.7f, 0.7f, 0.85f, 1.0f, &halo);
	flush_batch();
	grl_rlgl_enable_depth_mask();
	grl_draw_end_blend_mode();
}

/*
 * M19 (U19.3): the realm's raid where the player is: a gate's portal and
 * its column of light at the gate's site (the realm's news), the sigil
 * stone in its plane, and over a world boss's spot or a raided town's
 * square a column of light in the boss's orange or the raid's gold.
 */
static void
draw_online_raid(
	LfGame       *game,
	const gfloat *eye,
	gdouble       time
){
	g_autoptr(LfRaid) raid = NULL;
	LfOnlineWorld *world;
	LrgBeaconShape shape;
	gboolean sigil;
	gfloat where[3];

	world = lf_online_world_get_for_session(game->session);
	if (world == NULL || !lf_online_world_get_raid_mark(world, game->session, &sigil, where))
		return;
	if (sigil) {
		draw_sigil(eye, where, time);
		return;
	}
	raid = lf_online_world_find_raid(world,
	                                 lf_online_client_get_room(lf_online_world_get_client(world)));
	if (raid == NULL)
		return;
	if (raid->kind == LF_RAID_KIND_GATE)
		draw_portal(eye, where, time);
	if (!lrg_beacon_compute(NULL, eye, where, time, &shape))
		return;
	if (raid->kind == LF_RAID_KIND_GATE)
		lrg_beacon_draw(&shape, GATE_R, GATE_G, GATE_B);
	else if (raid->kind == LF_RAID_KIND_WORLD_BOSS)
		lrg_beacon_draw(&shape, 255, 140, 20);
	else
		lrg_beacon_draw(&shape, 240, 200, 60);
}

void
lf_game_draw_world_gates(
	LfGame       *game,
	const gfloat *eye
){
	LrgBeaconShape shape;
	LfGates *gates;
	gfloat where[3];
	gdouble time;

	if (game->session == NULL)
		return;
	time = lf_session_get_time(game->session);
	draw_online_raid(game, eye, time);
	gates = lf_gates_get_for_session(game->session);
	if (gates == NULL)
		return;
	if (lf_gates_get_position(gates, where)) {
		draw_portal(eye, where, time);
		/* the column of light that shows it from the town and the road */
		if (lrg_beacon_compute(NULL, eye, where, time, &shape))
			lrg_beacon_draw(&shape, GATE_R, GATE_G, GATE_B);
	} else if (lf_gates_get_sigil_position(gates, where)) {
		draw_sigil(eye, where, time);
	}
}
