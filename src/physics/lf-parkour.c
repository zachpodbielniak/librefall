/*
 * lf-parkour.c - parkour and climbing: the ledge sensor and the skill laws
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M10 (U10.4).  Ported from Daggerfall Online's Parkour-Arc
 * (src/player/parkour.js, "Enhanced Climbing" CLIMB1 to CLIMB3;
 * Copyright (c) 2026 Lattymoy, MIT License: "Permission is hereby
 * granted, free of charge, to any person obtaining a copy of this
 * software ... to deal in the Software without restriction"; the full
 * notice is in docs/licenses.org).  The laws (reach, catch hold, grip,
 * shimmy, mantle and vault pace, leaps) keep its constants; the sensors
 * keep its stages (the wall scan, the open rung, the lip, the top's
 * depth, the landing, the proven path, the edge for the climb down, the
 * running leap's drop) over librefall's collision world, and leave out
 * what Daggerfall Online needed for its own collider (crack scans, eave
 * searches, the band checks of its resolve).  See docs/physics/parkour.org.
 *
 * Everything here is pure: the collision world is handed in and nothing
 * is kept between calls.
 */

#include "librefall.h"
#include "physics/lf-physics-private.h"

#include <math.h>
#include <string.h>

/* the sensor's numbers (parkour.js PARKOUR_*) */
#define WALL_REACH       (0.5f)   /* how far past the capsule's side a face is grabbed */
#define FACING_DOT       (0.6427876f)   /* cos 50: the look meets the face within 50 degrees */
#define FACE_MAX_NY      (0.5f)   /* a face is a wall while |n.y| is at most this */
#define TOP_MIN_NY       (0.6427876f)   /* a top within 50 degrees of level */
#define SCAN_STEP        (0.1f)   /* the wall scan's rung */
#define FACE_LEAN        (0.08f)  /* a rung meeting the face this much farther still is the face */
#define EDGE_INSET       (0.03f)  /* the lip ray comes down this far past the face */
#define UNDER            (0.02f)  /* the face must run up to this under the lip */
#define TOP_INSET        (0.12f)  /* a landing stands the radius + this past the face */
#define TOP_PROBE        (0.3f)   /* top rays start this far over the lip */
#define TOP_STEP         (0.1f)
#define TOP_WALK         (1.0f)
#define TOP_DROP         (0.1f)   /* the top ends where a ray finds nothing within this under the lip */
#define TOP_RISE         (0.25f)  /* a top ray meeting something higher than this over the lip met a wall */
#define MIN_STAND_DEPTH  (0.28f)
#define MID_STAND_DEPTH  (0.52f)  /* tops up to this deep are landed on in their middle */
#define FOOTING          (0.15f)  /* the floor before a face within this of the feet is the body's own */
#define UP_GAP           (0.04f)  /* the rise keeps this off the face and over the lip */
#define FIT_EPS          (0.03f)
#define PATH_STEP        (0.08f)
#define MANTLE_ARC       (0.03f)
#define LIP_FOLLOW       (0.15f)
#define CROUCH_HEIGHT    (0.9f)
#define BISECT           (5)
/* the climb down's edge (CLIMB-DOWN) */
#define EDGE_DROP        (1.0f)
#define EDGE_AHEAD       (0.35f)  /* parkour.js 0.1; a low rim at the edge (a wall walk's) needs more */
#define EDGE_PROBE       (0.5f)   /* floor rays start over a step (0.4), so a rim reads as floor */
#define EDGE_BISECT      (6)
#define EDGE_FACE_DROP   (0.1f)
#define EDGE_FACE_OUT    (0.6f)
#define EDGE_FLOOR_NY    (0.3420201f)   /* cos 70 */
#define LEAP_SCAN        (0.1f)

/* the laws (CLIMB1 to CLIMB3) */
#define LOAD_CUT         (0.3f)
#define CATCH_HOLD_MIN   (5.0f)
#define CATCH_HOLD_MAX   (15.0f)
#define GRIP_MIN_S       (6.0f)
#define GRIP_MAX_S       (30.0f)
#define GRIP_TIRED       (0.35f)
#define SHIMMY_MIN       (0.6f)
#define SHIMMY_MAX       (1.4f)
#define LEAP_SIDE_MIN    (1.5f)
#define LEAP_SIDE_MAX    (2.5f)
#define LEAP_UP_MIN      (1.0f)
#define LEAP_UP_MAX      (1.8f)
#define LEAP_SPEED_MIN   (4.0f)
#define LEAP_SPEED_MAX   (6.0f)
#define EJECT_OUT_MIN    (3.5f)
#define EJECT_OUT_MAX    (5.5f)
#define EJECT_UP_MIN     (3.0f)
#define EJECT_UP_MAX     (4.5f)
#define RUNLEAP_DIST_MIN (4.0f)
#define RUNLEAP_DIST_MAX (7.0f)
#define RUNLEAP_APEX_MIN (0.45f)
#define RUNLEAP_APEX_MAX (0.8f)

G_DEFINE_ENUM_TYPE(LfParkourState, lf_parkour_state,
	G_DEFINE_ENUM_VALUE(LF_PARKOUR_STATE_NONE, "none"),
	G_DEFINE_ENUM_VALUE(LF_PARKOUR_STATE_MANTLE, "mantle"),
	G_DEFINE_ENUM_VALUE(LF_PARKOUR_STATE_CLAMBER, "clamber"),
	G_DEFINE_ENUM_VALUE(LF_PARKOUR_STATE_VAULT, "vault"),
	G_DEFINE_ENUM_VALUE(LF_PARKOUR_STATE_HANG, "hang"),
	G_DEFINE_ENUM_VALUE(LF_PARKOUR_STATE_CLIMB, "climb"),
	G_DEFINE_ENUM_VALUE(LF_PARKOUR_STATE_LOWER, "lower"),
	G_DEFINE_ENUM_VALUE(LF_PARKOUR_STATE_LEAP, "leap"),
	G_DEFINE_ENUM_VALUE(LF_PARKOUR_STATE_FLIGHT, "flight"),
	G_DEFINE_ENUM_VALUE(LF_PARKOUR_STATE_WALL_RUN, "wall-run"))

G_DEFINE_FLAGS_TYPE(LfParkourFlags, lf_parkour_flags,
	G_DEFINE_ENUM_VALUE(LF_PARKOUR_NONE, "none"),
	G_DEFINE_ENUM_VALUE(LF_PARKOUR_MANTLE, "mantle"),
	G_DEFINE_ENUM_VALUE(LF_PARKOUR_VAULT, "vault"),
	G_DEFINE_ENUM_VALUE(LF_PARKOUR_HANG, "hang"),
	G_DEFINE_ENUM_VALUE(LF_PARKOUR_FREE_CLIMB, "free-climb"),
	G_DEFINE_ENUM_VALUE(LF_PARKOUR_CLIMB_DOWN, "climb-down"),
	G_DEFINE_ENUM_VALUE(LF_PARKOUR_LEAPS, "leaps"),
	G_DEFINE_ENUM_VALUE(LF_PARKOUR_HANDS, "hands"),
	G_DEFINE_ENUM_VALUE(LF_PARKOUR_ALL, "all"))

G_DEFINE_ENUM_TYPE(LfParkourLeap, lf_parkour_leap,
	G_DEFINE_ENUM_VALUE(LF_PARKOUR_LEAP_UP, "up"),
	G_DEFINE_ENUM_VALUE(LF_PARKOUR_LEAP_LEFT, "left"),
	G_DEFINE_ENUM_VALUE(LF_PARKOUR_LEAP_RIGHT, "right"),
	G_DEFINE_ENUM_VALUE(LF_PARKOUR_LEAP_BACK, "back"))

G_DEFINE_ENUM_TYPE(LfLedgeResult, lf_ledge_result,
	G_DEFINE_ENUM_VALUE(LF_LEDGE_RESULT_LIP, "lip"),
	G_DEFINE_ENUM_VALUE(LF_LEDGE_RESULT_NO_WALL, "no-wall"),
	G_DEFINE_ENUM_VALUE(LF_LEDGE_RESULT_NO_LIP, "no-lip"),
	G_DEFINE_ENUM_VALUE(LF_LEDGE_RESULT_STAIR, "stair"),
	G_DEFINE_ENUM_VALUE(LF_LEDGE_RESULT_NO_TOP, "no-top"))

G_DEFINE_BOXED_TYPE(LfLedge, lf_ledge, lf_ledge_copy, lf_ledge_free)

LfLedge *
lf_ledge_copy(const LfLedge *self)
{
	g_return_val_if_fail(self != NULL, NULL);

	return (LfLedge *)g_memdup2(self, sizeof(LfLedge));
}

void
lf_ledge_free(LfLedge *self)
{
	g_free(self);
}

/* ------------------------------------------------------------------ */
/* the laws                                                            */

static gfloat
skill01(gint skill)
{
	return (gfloat)CLAMP(skill, 0, 100) / 100.0f;
}

static gfloat
lerpf(
	gfloat a,
	gfloat b,
	gfloat t
){
	return a + (b - a) * t;
}

gfloat
lf_parkour_reach(
	gint     climbing,
	gboolean overencumbered
){
	/* parkourReach: the chest at 0, full stretch at 100, less under a heavy pack */
	return lerpf(LF_PARKOUR_REACH_MIN, LF_PARKOUR_REACH_MAX, skill01(climbing)) -
	       (overencumbered ? LOAD_CUT : 0.0f);
}

gfloat
lf_parkour_catch_hold(gint climbing)
{
	return lerpf(CATCH_HOLD_MIN, CATCH_HOLD_MAX, skill01(climbing));
}

gfloat
lf_parkour_grip_seconds(
	gint   climbing,
	gfloat fatigue
){
	if (!isfinite(fatigue))
		fatigue = 0.0f;
	return lerpf(GRIP_MIN_S, GRIP_MAX_S, skill01(climbing)) *
	       lerpf(GRIP_TIRED, 1.0f, CLAMP(fatigue, 0.0f, 1.0f));
}

gfloat
lf_parkour_shimmy_speed(gint climbing)
{
	return lerpf(SHIMMY_MIN, SHIMMY_MAX, skill01(climbing));
}

gfloat
lf_parkour_mantle_duration(
	gfloat rise,
	gint   climbing
){
	return (0.25f + 0.22f * MAX(0.0f, rise)) * (1.3f - 0.5f * skill01(climbing));
}

gfloat
lf_parkour_vault_duration(
	gfloat rise,
	gint   jumping
){
	return (0.22f + 0.12f * MAX(0.0f, rise)) * (1.2f - 0.3f * skill01(jumping));
}

gfloat
lf_parkour_leap_side_reach(gint jumping)
{
	return lerpf(LEAP_SIDE_MIN, LEAP_SIDE_MAX, skill01(jumping));
}

gfloat
lf_parkour_leap_up_reach(gint jumping)
{
	return lerpf(LEAP_UP_MIN, LEAP_UP_MAX, skill01(jumping));
}

gfloat
lf_parkour_leap_speed(gint jumping)
{
	return lerpf(LEAP_SPEED_MIN, LEAP_SPEED_MAX, skill01(jumping));
}

void
lf_parkour_eject_launch(
	gint    jumping,
	gfloat *out_speed,
	gfloat *up_speed
){
	if (out_speed != NULL)
		*out_speed = lerpf(EJECT_OUT_MIN, EJECT_OUT_MAX, skill01(jumping));
	if (up_speed != NULL)
		*up_speed = lerpf(EJECT_UP_MIN, EJECT_UP_MAX, skill01(jumping));
}

gfloat
lf_parkour_run_leap_distance(gint jumping)
{
	return lerpf(RUNLEAP_DIST_MIN, RUNLEAP_DIST_MAX, skill01(jumping));
}

void
lf_parkour_run_leap_launch(
	gint    jumping,
	gfloat  gravity,
	gfloat *along,
	gfloat *up
){
	gfloat apex;
	gfloat dist;
	gfloat vy;

	/* runLeapLaunch: the apex and the distance are the law */
	if (!isfinite(gravity) || gravity <= 0.0f)
		gravity = 20.0f;
	apex = lerpf(RUNLEAP_APEX_MIN, RUNLEAP_APEX_MAX, skill01(jumping));
	dist = lf_parkour_run_leap_distance(jumping);
	vy = sqrtf(2.0f * gravity * apex);
	if (up != NULL)
		*up = vy;
	if (along != NULL)
		*along = dist / ((2.0f * vy) / gravity);
}

/* ------------------------------------------------------------------ */
/* ray helpers                                                         */

/* the direction made level and unit; FALSE when it has no length */
static gboolean
level_unit(
	const gfloat *in,
	gfloat       *out
){
	gfloat len;

	len = sqrtf(in[0] * in[0] + in[2] * in[2]);
	if (!isfinite(len) || len < 1e-4f)
		return FALSE;
	out[0] = in[0] / len;
	out[1] = 0.0f;
	out[2] = in[2] / len;
	return TRUE;
}

/* a level ray meeting a wall (|n.y| <= FACE_MAX_NY); the normal made level */
static gboolean
face_hit(
	LfCollisionWorld *world,
	const gfloat     *origin,
	const gfloat     *dir,
	gfloat            distance,
	gfloat           *out_distance,
	gfloat           *out_normal
){
	LfCollisionHit hit;
	gfloat n[3];

	if (!lf_collision_world_raycast_solid(world, origin, dir, distance, &hit))
		return FALSE;
	if (fabsf(hit.normal[1]) > FACE_MAX_NY)
		return FALSE;
	if (!level_unit(hit.normal, n))
		return FALSE;
	/* triangles are double-sided: the normal faces the ray's origin */
	if (n[0] * dir[0] + n[2] * dir[2] > 0.0f) {
		n[0] = -n[0];
		n[2] = -n[2];
	}
	*out_distance = hit.distance;
	memcpy(out_normal, n, sizeof(n));
	return TRUE;
}

/* a top under (x, from_y, z) within reach: its height and slope cosine */
static gboolean
top_at(
	LfCollisionWorld *world,
	gfloat            x,
	gfloat            from_y,
	gfloat            z,
	gfloat            reach,
	gfloat            min_ny,
	gfloat           *out_y,
	gfloat           *out_ny
){
	LfCollisionHit hit;
	gfloat origin[3];
	gfloat down[3] = { 0.0f, -1.0f, 0.0f };
	gfloat ny;

	origin[0] = x;
	origin[1] = from_y;
	origin[2] = z;
	if (!lf_collision_world_raycast_solid(world, origin, down, reach, &hit))
		return FALSE;
	ny = fabsf(hit.normal[1]);
	if (ny < min_ny)
		return FALSE;
	*out_y = hit.position[1];
	if (out_ny != NULL)
		*out_ny = ny;
	return TRUE;
}

gboolean
lf_parkour_capsule_fits(
	LfCollisionWorld *world,
	const gfloat     *feet,
	gfloat            radius,
	gfloat            height
){
	gfloat lifted[3];

	g_return_val_if_fail(LF_IS_COLLISION_WORLD(world), FALSE);
	g_return_val_if_fail(feet != NULL, FALSE);

	lifted[0] = feet[0];
	lifted[1] = feet[1] + FIT_EPS;
	lifted[2] = feet[2];
	return lf_collision_world_can_stand(world, lifted, radius, height);
}

/*
 * lf_parkour_path_clear:
 * pathClear: the body fits at every point of the path from @from over
 * @mid to @to at least every PATH_STEP (the end points included), with a
 * small arc over the second leg.
 */
gboolean
lf_parkour_path_clear(
	LfCollisionWorld *world,
	const gfloat     *from,
	const gfloat     *mid,
	const gfloat     *to,
	gfloat            arc,
	gfloat            radius,
	gfloat            height
){
	const gfloat *legs[3];
	guint leg;

	g_return_val_if_fail(LF_IS_COLLISION_WORLD(world), FALSE);
	g_return_val_if_fail(from != NULL && mid != NULL && to != NULL, FALSE);

	legs[0] = from;
	legs[1] = mid;
	legs[2] = to;
	for (leg = 0; leg < 2; leg++) {
		const gfloat *a = legs[leg];
		const gfloat *b = legs[leg + 1];
		gfloat len;
		guint n;
		guint i;

		len = sqrtf((b[0] - a[0]) * (b[0] - a[0]) + (b[1] - a[1]) * (b[1] - a[1]) +
		            (b[2] - a[2]) * (b[2] - a[2]));
		n = MAX(1u, (guint)ceilf(len / PATH_STEP));
		for (i = (leg == 0 ? 0u : 1u); i <= n; i++) {
			gfloat t;
			gfloat p[3];

			t = (gfloat)i / (gfloat)n;
			p[0] = a[0] + (b[0] - a[0]) * t;
			p[1] = a[1] + (b[1] - a[1]) * t;
			p[2] = a[2] + (b[2] - a[2]) * t;
			if (leg == 1)
				p[1] += arc * sinf(t * (gfloat)G_PI);
			/* the start is where the body stands now: it fits by definition */
			if (leg == 0 && i == 0)
				continue;
			if (!lf_parkour_capsule_fits(world, p, radius, height))
				return FALSE;
		}
	}
	return TRUE;
}

void
lf_parkour_hang_feet(
	const LfLedge *ledge,
	gfloat         radius,
	gfloat        *feet
){
	g_return_if_fail(ledge != NULL);
	g_return_if_fail(feet != NULL);

	feet[0] = ledge->face[0] + ledge->normal[0] * (radius + UP_GAP);
	feet[1] = ledge->lip_y - LF_PARKOUR_HANG_DROP;
	feet[2] = ledge->face[2] + ledge->normal[2] * (radius + UP_GAP);
}

/* ------------------------------------------------------------------ */
/* the ledge sensor                                                    */

/*
 * measure_depth:
 * topProfile: down rays walk the top away from the face every TOP_STEP
 * to TOP_WALK; it ends where a ray finds nothing within TOP_DROP under
 * the lip (or meets a wall over it), bisected to a centimetre.
 */
static gfloat
measure_depth(
	LfCollisionWorld *world,
	const gfloat     *face,
	const gfloat     *into,
	gfloat            lip_y
){
	gfloat last_good;
	gfloat s;

	last_good = 0.0f;
	for (s = TOP_STEP; s <= TOP_WALK + 1e-4f; s += TOP_STEP) {
		gfloat y;
		gboolean on;

		on = top_at(world, face[0] + into[0] * s, lip_y + TOP_PROBE, face[2] + into[2] * s,
		            TOP_PROBE + TOP_DROP, TOP_MIN_NY, &y, NULL) &&
		     y <= lip_y + TOP_RISE - 0.01f && y >= lip_y - TOP_DROP;
		if (!on) {
			gfloat lo;
			gfloat hi;
			guint i;

			lo = last_good;
			hi = s;
			for (i = 0; i < BISECT; i++) {
				gfloat mid;

				mid = 0.5f * (lo + hi);
				if (top_at(world, face[0] + into[0] * mid, lip_y + TOP_PROBE, face[2] + into[2] * mid,
				           TOP_PROBE + TOP_DROP, TOP_MIN_NY, &y, NULL) &&
				    y <= lip_y + TOP_RISE - 0.01f && y >= lip_y - TOP_DROP)
					lo = mid;
				else
					hi = mid;
			}
			return lo;
		}
		last_good = s;
	}
	return TOP_WALK;
}

/*
 * find_landing:
 * The landing on the top (parkour.js stage 5): the radius + TOP_INSET
 * past the face, or the middle of a top under MID_STAND_DEPTH deep; the
 * surface there must be the lip's own; the body fits standing, else
 * crouched, at the point or slid 0.15 and 0.3 along the face either
 * way; and the whole way to it is proven.
 */
static void
find_landing(
	LfCollisionWorld *world,
	const gfloat     *feet,
	gfloat            radius,
	gfloat            height,
	LfLedge          *ledge
){
	static const gfloat nudges[] = { 0.0f, 0.15f, -0.15f, 0.3f, -0.3f };
	gfloat into[3];
	gfloat tangent[3];
	gfloat offset;
	guint pass;
	guint i;

	if (ledge->depth < MIN_STAND_DEPTH)
		return;
	into[0] = -ledge->normal[0];
	into[1] = 0.0f;
	into[2] = -ledge->normal[2];
	tangent[0] = -into[2];
	tangent[1] = 0.0f;
	tangent[2] = into[0];
	offset = ledge->depth < MID_STAND_DEPTH ? 0.5f * ledge->depth : MIN(radius + TOP_INSET, ledge->depth);

	/* standing first, then crouched */
	for (pass = 0; pass < 2; pass++) {
		gfloat body;

		body = pass == 0 ? height : CROUCH_HEIGHT;
		for (i = 0; i < G_N_ELEMENTS(nudges); i++) {
			gfloat land[3];
			gfloat up[3];
			gfloat y;
			gfloat ny;
			gfloat fx;
			gfloat fz;

			fx = ledge->face[0] + tangent[0] * nudges[i];
			fz = ledge->face[2] + tangent[2] * nudges[i];
			if (!top_at(world, fx + into[0] * offset, ledge->lip_y + TOP_PROBE, fz + into[2] * offset,
			            TOP_PROBE + TOP_DROP + 0.2f, TOP_MIN_NY, &y, &ny))
				continue;
			/* the lip's own surface, not the next stair a riser up */
			if (fabsf(y - ledge->lip_y) > 0.1f + offset * 1.2f)
				continue;
			land[0] = fx + into[0] * offset;
			/* the capsule's round foot rests on a slope, not in it */
			land[1] = y + (radius / MAX(ny, 0.1f) - radius);
			land[2] = fz + into[2] * offset;
			if (!lf_parkour_capsule_fits(world, land, radius, body))
				continue;
			up[0] = fx + ledge->normal[0] * (radius + UP_GAP);
			up[1] = MAX(feet[1], ledge->lip_y) + UP_GAP;
			up[2] = fz + ledge->normal[2] * (radius + UP_GAP);
			if (!lf_parkour_path_clear(world, feet, up, land, MANTLE_ARC, radius, body))
				continue;
			ledge->can_stand = TRUE;
			ledge->crouch = pass == 1;
			memcpy(ledge->landing, land, sizeof(land));
			return;
		}
	}
}

gboolean
lf_parkour_sense_ledge(
	LfCollisionWorld *world,
	const gfloat     *feet,
	const gfloat     *direction,
	gfloat            radius,
	gfloat            height,
	gfloat            low,
	gfloat            high,
	LfLedge          *out
){
	gfloat d[3];
	gfloat n[3];
	gfloat origin[3];
	gfloat face_h;
	gfloat face_dist;
	gfloat open_h;
	gfloat face[3];
	gfloat into[3];
	gfloat lip_y;
	gfloat floor_y;
	gfloat dist;
	gfloat h;
	gboolean found;
	gboolean steep;
	gfloat inset;
	gfloat any_top;

	g_return_val_if_fail(out != NULL, FALSE);
	memset(out, 0, sizeof(*out));
	out->result = LF_LEDGE_RESULT_NO_WALL;
	g_return_val_if_fail(LF_IS_COLLISION_WORLD(world), FALSE);
	g_return_val_if_fail(feet != NULL && direction != NULL, FALSE);

	if (!level_unit(direction, d) || !isfinite(low) || !isfinite(high) || high < low)
		return FALSE;

	/* 1. the wall: the lowest level rung meeting a face the look meets square enough */
	found = FALSE;
	face_h = 0.0f;
	face_dist = 0.0f;
	for (h = low; h <= high + 1e-4f; h += SCAN_STEP) {
		origin[0] = feet[0];
		origin[1] = feet[1] + h;
		origin[2] = feet[2];
		if (face_hit(world, origin, d, radius + WALL_REACH, &dist, n) &&
		    -(n[0] * d[0] + n[2] * d[2]) >= FACING_DOT) {
			found = TRUE;
			face_h = h;
			face_dist = dist;
			break;
		}
	}
	if (!found)
		return FALSE;
	face[0] = feet[0] + d[0] * face_dist;
	face[1] = feet[1] + face_h;
	face[2] = feet[2] + d[2] * face_dist;
	memcpy(out->face, face, sizeof(face));
	memcpy(out->normal, n, sizeof(n));
	into[0] = -n[0];
	into[1] = 0.0f;
	into[2] = -n[2];

	/*
	 * 2. the open: the first rung that meets nothing within FACE_LEAN
	 * past the rung below it, so a face that leans back (a battered
	 * wall, a steep coping) is followed up; the face then stands where
	 * the last rung met it
	 */
	open_h = -1.0f;
	for (h = face_h + SCAN_STEP; h <= high + SCAN_STEP + 1e-4f; h += SCAN_STEP) {
		LfCollisionHit hit;

		origin[0] = feet[0];
		origin[1] = feet[1] + h;
		origin[2] = feet[2];
		if (!lf_collision_world_raycast_solid(world, origin, d, face_dist + FACE_LEAN, &hit)) {
			open_h = h;
			break;
		}
		face_dist = MAX(face_dist, hit.distance);
	}
	if (open_h < 0.0f) {
		out->result = LF_LEDGE_RESULT_NO_LIP;
		return FALSE;
	}
	face[0] = feet[0] + d[0] * face_dist;
	face[2] = feet[2] + d[2] * face_dist;
	memcpy(out->face, face, sizeof(face));

	/*
	 * 3. the lip: straight down just past the face from the open rung;
	 * a face followed up its lean may end right at its edge, so the ray
	 * is asked just short of it too
	 */
	steep = FALSE;
	inset = EDGE_INSET;
	if (!top_at(world, face[0] + into[0] * inset, feet[1] + open_h, face[2] + into[2] * inset,
	            open_h - face_h + SCAN_STEP, 0.05f, &any_top, NULL))
		inset = -EDGE_INSET;
	if (!top_at(world, face[0] + into[0] * inset, feet[1] + open_h, face[2] + into[2] * inset,
	            open_h - face_h + SCAN_STEP, TOP_MIN_NY, &lip_y, NULL)) {
		gfloat lo;
		gfloat hi;
		gfloat any_y;
		guint i;

		/*
		 * a steep coping (Daggerfall's city walls end in a chamfer far
		 * too steep to stand on, with the wall walk behind and below
		 * it): the lip is where the face ends, bisected between the
		 * last rung that met it and the open one, and the top has no
		 * depth - the clamber's, or a hang's
		 */
		if (!top_at(world, face[0] + into[0] * inset, feet[1] + open_h, face[2] + into[2] * inset,
		            open_h - face_h + SCAN_STEP, 0.05f, &any_y, NULL)) {
			out->result = LF_LEDGE_RESULT_NO_TOP;
			return FALSE;
		}
		lo = open_h - SCAN_STEP;
		hi = open_h;
		for (i = 0; i < BISECT; i++) {
			LfCollisionHit hit;
			gfloat mid;

			mid = 0.5f * (lo + hi);
			origin[0] = feet[0];
			origin[1] = feet[1] + mid;
			origin[2] = feet[2];
			if (lf_collision_world_raycast_solid(world, origin, d, face_dist + FACE_LEAN, &hit))
				lo = mid;
			else
				hi = mid;
		}
		lip_y = feet[1] + lo;
		steep = TRUE;
	}
	out->lip_y = lip_y;
	out->height = lip_y - feet[1];
	out->face[1] = lip_y;
	if (out->height < low - SCAN_STEP || out->height > high + 0.02f) {
		out->result = LF_LEDGE_RESULT_NO_TOP;
		return FALSE;
	}
	/* the face runs up to the lip: a level ray just under it meets the face */
	origin[0] = feet[0];
	origin[1] = lip_y - UNDER;
	origin[2] = feet[2];
	if (out->height - UNDER > 0.05f &&
	    !face_hit(world, origin, d, face_dist + FACE_LEAN + 0.05f, &dist, n)) {
		out->result = LF_LEDGE_RESULT_NO_TOP;
		return FALSE;
	}
	/*
	 * the riser: the floor just in front of the face must be the
	 * body's own (a tread standing higher between the body and the
	 * face is a stair the walk climbs)
	 */
	if (top_at(world, face[0] + out->normal[0] * 0.05f, lip_y - 0.05f, face[2] + out->normal[2] * 0.05f,
	           MAX(0.0f, lip_y - 0.05f - feet[1]) + 0.3f, TOP_MIN_NY, &floor_y, NULL) &&
	    floor_y > feet[1] + FOOTING) {
		out->result = LF_LEDGE_RESULT_STAIR;
		return FALSE;
	}

	/* 4. the top: its depth from the face (none on a steep coping) */
	out->depth = steep ? 0.0f : measure_depth(world, face, into, lip_y);

	/* 5. the landing, proven */
	find_landing(world, feet, radius, height, out);

	/* 6. room to hang under it */
	{
		gfloat hang[3];

		lf_parkour_hang_feet(out, radius, hang);
		out->hang_fits = lf_parkour_capsule_fits(world, hang, radius, height);
	}
	out->result = LF_LEDGE_RESULT_LIP;
	return TRUE;
}

gboolean
lf_parkour_sense_grip(
	LfCollisionWorld *world,
	const gfloat     *face,
	const gfloat     *normal,
	gfloat            lip_y,
	gfloat            radius,
	gfloat            height,
	LfLedge          *out
){
	gfloat n[3];
	gfloat feet[3];
	gfloat look[3];

	g_return_val_if_fail(out != NULL, FALSE);
	memset(out, 0, sizeof(*out));
	out->result = LF_LEDGE_RESULT_NO_WALL;
	g_return_val_if_fail(LF_IS_COLLISION_WORLD(world), FALSE);
	g_return_val_if_fail(face != NULL && normal != NULL, FALSE);

	if (!level_unit(normal, n) || !isfinite(lip_y))
		return FALSE;
	/* the ledge sensor asked from the body hanging there, looking at the face */
	feet[0] = face[0] + n[0] * (radius + UP_GAP);
	feet[1] = lip_y - LF_PARKOUR_HANG_DROP;
	feet[2] = face[2] + n[2] * (radius + UP_GAP);
	look[0] = -n[0];
	look[1] = 0.0f;
	look[2] = -n[2];
	if (!lf_parkour_sense_ledge(world, feet, look, radius, height,
	                            LF_PARKOUR_HANG_DROP - LIP_FOLLOW - SCAN_STEP,
	                            LF_PARKOUR_HANG_DROP + LIP_FOLLOW, out))
		return FALSE;
	if (fabsf(out->lip_y - lip_y) > LIP_FOLLOW + SCAN_STEP)
		return FALSE;
	return out->hang_fits;
}

/* floorAt: walkable floor under (x, top, z) within reach, or FALSE */
static gboolean
floor_at(
	LfCollisionWorld *world,
	gfloat            x,
	gfloat            top,
	gfloat            z,
	gfloat            reach,
	gfloat           *out_y
){
	return top_at(world, x, top, z, reach, EDGE_FLOOR_NY, out_y, NULL);
}

gboolean
lf_parkour_sense_edge(
	LfCollisionWorld *world,
	const gfloat     *feet,
	const gfloat     *direction,
	gfloat            radius,
	gfloat            height,
	LfLedge          *out
){
	gfloat d[3];
	gfloat n[3];
	gfloat top;
	gfloat reach;
	gfloat ahead;
	gfloat lo;
	gfloat hi;
	gfloat lip_y;
	gfloat y;
	gfloat origin[3];
	gfloat back[3];
	gfloat face[3];
	gfloat dist;
	gfloat up[3];
	gfloat hang[3];
	guint i;

	g_return_val_if_fail(out != NULL, FALSE);
	memset(out, 0, sizeof(*out));
	out->result = LF_LEDGE_RESULT_NO_WALL;
	g_return_val_if_fail(LF_IS_COLLISION_WORLD(world), FALSE);
	g_return_val_if_fail(feet != NULL && direction != NULL, FALSE);

	if (!level_unit(direction, d))
		return FALSE;
	top = feet[1] + EDGE_PROBE;
	reach = EDGE_PROBE + EDGE_DROP;
	ahead = radius + EDGE_AHEAD;

	/* 1. the edge: floor under the axis, none at the front; bisected */
	if (floor_at(world, feet[0] + d[0] * ahead, top, feet[2] + d[2] * ahead, reach, &y))
		return FALSE;
	if (!floor_at(world, feet[0], top, feet[2], reach, &lip_y))
		return FALSE;
	lo = 0.0f;
	hi = ahead;
	for (i = 0; i < EDGE_BISECT; i++) {
		gfloat mid;

		mid = 0.5f * (lo + hi);
		if (floor_at(world, feet[0] + d[0] * mid, top, feet[2] + d[2] * mid, reach, &y)) {
			lo = mid;
			lip_y = y;
		} else {
			hi = mid;
		}
	}

	/* 2. the face under it: a level ray back toward the edge from out past it */
	origin[0] = feet[0] + d[0] * (lo + EDGE_FACE_OUT);
	origin[1] = lip_y - EDGE_FACE_DROP;
	origin[2] = feet[2] + d[2] * (lo + EDGE_FACE_OUT);
	back[0] = -d[0];
	back[1] = 0.0f;
	back[2] = -d[2];
	if (!face_hit(world, origin, back, EDGE_FACE_OUT + WALL_REACH, &dist, n) ||
	    n[0] * d[0] + n[2] * d[2] < FACING_DOT)
		return FALSE;
	face[0] = origin[0] - d[0] * dist;
	face[1] = lip_y;
	face[2] = origin[2] - d[2] * dist;

	/* 3. the hang under it, and the way out over the edge and down proven */
	{
		static const gfloat rises[] = { 0.0f, 0.25f, 0.5f };
		gboolean held;

		/* the hold may be a low rim over the floor's edge (up to a step over it) */
		held = FALSE;
		for (i = 0; i < G_N_ELEMENTS(rises) && !held; i++)
			held = lf_parkour_sense_grip(world, face, n, lip_y + rises[i], radius, height, out);
		if (!held)
			return FALSE;
	}
	lf_parkour_hang_feet(out, radius, hang);
	up[0] = hang[0];
	up[1] = MAX(feet[1], out->lip_y) + UP_GAP;
	up[2] = hang[2];
	if (!lf_parkour_path_clear(world, feet, up, hang, 0.0f, radius, height))
		return FALSE;
	return TRUE;
}

gboolean
lf_parkour_sense_drop(
	LfCollisionWorld *world,
	const gfloat     *feet,
	const gfloat     *direction,
	gfloat            radius,
	gfloat            ahead
){
	gfloat d[3];
	gfloat prev;
	gfloat s;

	g_return_val_if_fail(LF_IS_COLLISION_WORLD(world), FALSE);
	g_return_val_if_fail(feet != NULL && direction != NULL, FALSE);

	if (!level_unit(direction, d) || !isfinite(ahead))
		return FALSE;
	/* each sample asked from the floor the last one found: a break, not a staircase */
	prev = feet[1];
	for (s = radius; s <= radius + ahead + 1e-4f; s += LEAP_SCAN) {
		gfloat y;

		if (!floor_at(world, feet[0] + d[0] * s, prev + TOP_PROBE, feet[2] + d[2] * s,
		              TOP_PROBE + EDGE_DROP, &y))
			return TRUE;
		prev = y;
	}
	return FALSE;
}
