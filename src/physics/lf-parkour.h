/*
 * lf-parkour.h - parkour and climbing: the ledge sensor and the skill laws
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M10 (U10.4).  The behaviour is ported from Daggerfall Online's
 * Parkour-Arc ("Enhanced Climbing", src/player/parkour.js; Copyright (c)
 * 2026 Lattymoy, MIT License): the reach, grip, pace and leap laws and
 * their constants, the shape of the ledge sensor (a wall scan, the open
 * rung, the lip, the top's depth, a landing that fits) and of the moves.
 * See docs/physics/parkour.org and docs/licenses.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_PARKOUR_H
#define LF_PARKOUR_H

#include <glib-object.h>
#include "physics/lf-collision-world.h"

G_BEGIN_DECLS

/**
 * LfParkourState:
 * @LF_PARKOUR_STATE_NONE: no parkour move: the motor's own modes run
 * @LF_PARKOUR_STATE_MANTLE: climbing up a face and over its lip onto the top
 * @LF_PARKOUR_STATE_CLAMBER: climbing over a top too thin to stand on
 *   (a parapet, a fence) onto the floor behind it
 * @LF_PARKOUR_STATE_VAULT: passing over a low obstacle at a run
 * @LF_PARKOUR_STATE_HANG: holding a lip by the hands, the body under it;
 *   strafing shimmies along the lip and round its corners
 * @LF_PARKOUR_STATE_CLIMB: free-climbing a sheer wall on the grip
 * @LF_PARKOUR_STATE_LOWER: climbing down off an edge into a hang under it
 * @LF_PARKOUR_STATE_LEAP: leaping from a hold to another hold
 * @LF_PARKOUR_STATE_FLIGHT: airborne after a leap off a wall or a running
 *   leap off an edge; a lip in reach is caught
 * @LF_PARKOUR_STATE_WALL_RUN: running along a wall after a running jump
 *   beside it (gaps, `enhancements.parkour-wall-run`); Jump kicks off it
 *
 * The parkour sub-state of %LF_MOTOR_MODE_PARKOUR (every state but
 * @LF_PARKOUR_STATE_NONE runs in that mode, except @LF_PARKOUR_STATE_FLIGHT
 * which falls in %LF_MOTOR_MODE_GROUND).  Value nicks ("hang", "climb",
 * ...) are the names scripts and saves use.
 */
typedef enum {
	LF_PARKOUR_STATE_NONE,
	LF_PARKOUR_STATE_MANTLE,
	LF_PARKOUR_STATE_CLAMBER,
	LF_PARKOUR_STATE_VAULT,
	LF_PARKOUR_STATE_HANG,
	LF_PARKOUR_STATE_CLIMB,
	LF_PARKOUR_STATE_LOWER,
	LF_PARKOUR_STATE_LEAP,
	LF_PARKOUR_STATE_FLIGHT,
	LF_PARKOUR_STATE_WALL_RUN
} LfParkourState;

GType lf_parkour_state_get_type(void) G_GNUC_CONST;
#define LF_TYPE_PARKOUR_STATE (lf_parkour_state_get_type())

/**
 * LfParkourFlags:
 * @LF_PARKOUR_NONE: parkour off (the classic climb only)
 * @LF_PARKOUR_MANTLE: mantle and clamber onto and over lips in reach
 * @LF_PARKOUR_VAULT: vault low obstacles while moving forward
 * @LF_PARKOUR_HANG: catch and hang from lips, shimmy along them and
 *   round their corners
 * @LF_PARKOUR_FREE_CLIMB: free-climb sheer walls on the grip in place of
 *   the classic climb
 * @LF_PARKOUR_CLIMB_DOWN: crouched off an edge (walking backwards off a
 *   roof) into a hang under it
 * @LF_PARKOUR_LEAPS: leaps from a hang or a climb and running leaps off
 *   edges, scaled by the Jumping skill
 * @LF_PARKOUR_HANDS: first-person hands on the ledge (presentation only)
 * @LF_PARKOUR_ALL: every sub-feature
 *
 * Which parkour sub-features are on: `enhancements.parkour` switches the
 * whole of it, `enhancements.parkour-*` each part.
 */
typedef enum {
	LF_PARKOUR_NONE       = 0,
	LF_PARKOUR_MANTLE     = 1 << 0,
	LF_PARKOUR_VAULT      = 1 << 1,
	LF_PARKOUR_HANG       = 1 << 2,
	LF_PARKOUR_FREE_CLIMB = 1 << 3,
	LF_PARKOUR_CLIMB_DOWN = 1 << 4,
	LF_PARKOUR_LEAPS      = 1 << 5,
	LF_PARKOUR_HANDS      = 1 << 6,
	LF_PARKOUR_ALL        = 0x7f
} LfParkourFlags;

GType lf_parkour_flags_get_type(void) G_GNUC_CONST;
#define LF_TYPE_PARKOUR_FLAGS (lf_parkour_flags_get_type())

/**
 * LfParkourLeap:
 * @LF_PARKOUR_LEAP_UP: to a lip above the one held
 * @LF_PARKOUR_LEAP_LEFT: to a hold along the wall, the hands' left
 * @LF_PARKOUR_LEAP_RIGHT: to a hold along the wall, the hands' right
 * @LF_PARKOUR_LEAP_BACK: off the wall altogether (the eject)
 *
 * The way a leap from a hold goes.
 */
typedef enum {
	LF_PARKOUR_LEAP_UP,
	LF_PARKOUR_LEAP_LEFT,
	LF_PARKOUR_LEAP_RIGHT,
	LF_PARKOUR_LEAP_BACK
} LfParkourLeap;

GType lf_parkour_leap_get_type(void) G_GNUC_CONST;
#define LF_TYPE_PARKOUR_LEAP (lf_parkour_leap_get_type())

/**
 * LfLedgeResult:
 * @LF_LEDGE_RESULT_LIP: a lip with a top was found
 * @LF_LEDGE_RESULT_NO_WALL: no face in reach along the look
 * @LF_LEDGE_RESULT_NO_LIP: a face, but it runs on past the reach (a
 *   sheer wall: the free climb's)
 * @LF_LEDGE_RESULT_STAIR: the face is a riser of a stair the walk climbs
 * @LF_LEDGE_RESULT_NO_TOP: no top within the band at the face's lip
 *
 * What lf_parkour_sense_ledge() found.  A found lip may still have no
 * landing (#LfLedge.can_stand %FALSE): a thin top is the clamber's or the
 * vault's.
 */
typedef enum {
	LF_LEDGE_RESULT_LIP,
	LF_LEDGE_RESULT_NO_WALL,
	LF_LEDGE_RESULT_NO_LIP,
	LF_LEDGE_RESULT_STAIR,
	LF_LEDGE_RESULT_NO_TOP
} LfLedgeResult;

GType lf_ledge_result_get_type(void) G_GNUC_CONST;
#define LF_TYPE_LEDGE_RESULT (lf_ledge_result_get_type())

/**
 * LfLedge:
 * @result: what the sensor found
 * @face: (array fixed-size=3): the face at the lip's height, under the
 *   look (engine space)
 * @normal: (array fixed-size=3): the face's normal, level and unit,
 *   pointing out of the wall
 * @lip_y: engine Y of the top at the face's edge
 * @height: @lip_y over the feet the sensor was asked from
 * @depth: how far the top runs back from the face (at most 1)
 * @can_stand: a landing on the top fits the body (standing or crouched)
 * @crouch: the landing only fits crouched
 * @landing: (array fixed-size=3): the feet on the top when @can_stand
 * @hang_fits: a body hanging under the lip fits (see
 *   lf_parkour_hang_feet())
 * @eave: the lip is an eave's edge standing out over the wall (a roof's
 *   overhang caught from a free climb): @face is the edge, nothing stands
 *   under it, and climbing up goes straight onto the roof
 *
 * One answer of the ledge sensor.  Plain value type.
 */
typedef struct {
	LfLedgeResult result;
	gfloat        face[3];
	gfloat        normal[3];
	gfloat        lip_y;
	gfloat        height;
	gfloat        depth;
	gboolean      can_stand;
	gboolean      crouch;
	gfloat        landing[3];
	gboolean      hang_fits;
	gboolean      eave;
} LfLedge;

GType lf_ledge_get_type(void) G_GNUC_CONST;
#define LF_TYPE_LEDGE (lf_ledge_get_type())

/**
 * lf_ledge_copy:
 * @self: an #LfLedge
 *
 * Returns: (transfer full): a copy
 */
LfLedge *
lf_ledge_copy(const LfLedge *self);

/**
 * lf_ledge_free:
 * @self: (nullable): an #LfLedge from lf_ledge_copy()
 */
void
lf_ledge_free(LfLedge *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfLedge, lf_ledge_free)

/* ------------------------------------------------------------------ */
/* The laws (Parkour-Arc's numbers)                                    */

/**
 * LF_PARKOUR_REACH_MIN:
 *
 * The lip height over the feet a standing body's hands reach at Climbing
 * 0 (the chest).
 */
#define LF_PARKOUR_REACH_MIN (1.5f)

/**
 * LF_PARKOUR_REACH_MAX:
 *
 * The same at Climbing 100 (the arms at full stretch).
 */
#define LF_PARKOUR_REACH_MAX (2.1f)

/**
 * LF_PARKOUR_AIR_REACH:
 *
 * The extra reach in the air or on a wall (the arms are already up).
 */
#define LF_PARKOUR_AIR_REACH (0.15f)

/**
 * LF_PARKOUR_HANG_DROP:
 *
 * A hanging body's feet are this far under the lip (the eye just below
 * it).
 */
#define LF_PARKOUR_HANG_DROP (1.8f)

/**
 * LF_PARKOUR_HANG_LOW:
 *
 * A lip is held (hung from) only this high over the feet or higher; a
 * lower one is climbed onto.
 */
#define LF_PARKOUR_HANG_LOW (1.2f)

/**
 * LF_PARKOUR_VAULT_MAX:
 *
 * The highest lip a vault passes over (the waist).
 */
#define LF_PARKOUR_VAULT_MAX (1.2f)

/**
 * LF_PARKOUR_VAULT_DEPTH:
 *
 * A top that ends within this of its face is thin: vaulted or clambered
 * over rather than stood on.
 */
#define LF_PARKOUR_VAULT_DEPTH (0.9f)

/**
 * LF_PARKOUR_GRIP_LOW:
 *
 * Under this share of a full grip the grip is failing (the HUD line).
 */
#define LF_PARKOUR_GRIP_LOW (0.25f)

/**
 * lf_parkour_reach:
 * @climbing: the Climbing skill (with the race bonus), clamped to 0..100
 * @overencumbered: a heavy pack cuts the reach by 0.3
 *
 * Returns: the lip height over the feet the hands reach standing
 */
gfloat
lf_parkour_reach(
	gint     climbing,
	gboolean overencumbered
);

/**
 * lf_parkour_catch_hold:
 * @climbing: the Climbing skill, clamped to 0..100
 *
 * Returns: the longest fall a caught lip still holds: the fall damage
 *   threshold (5) at 0, three times it at 100
 */
gfloat
lf_parkour_catch_hold(gint climbing);

/**
 * lf_parkour_grip_seconds:
 * @climbing: the Climbing skill, clamped to 0..100
 * @fatigue: the body's Fatigue over its most, 0..1
 *
 * Returns: the seconds a fresh hold lasts (6 at Climbing 0 to 30 at
 *   100, times 0.35 at Fatigue 0 up to 1 at full Fatigue)
 */
gfloat
lf_parkour_grip_seconds(
	gint   climbing,
	gfloat fatigue
);

/**
 * lf_parkour_shimmy_speed:
 * @climbing: the Climbing skill, clamped to 0..100
 *
 * Returns: the shimmy's pace along a lip, units per second (0.6 to 1.4)
 */
gfloat
lf_parkour_shimmy_speed(gint climbing);

/**
 * lf_parkour_mantle_duration:
 * @rise: the lip's height over the feet
 * @climbing: the Climbing skill, clamped to 0..100
 *
 * Returns: the seconds a mantle takes: (0.25 + 0.22 rise) (1.3 - 0.5
 *   climbing / 100)
 */
gfloat
lf_parkour_mantle_duration(
	gfloat rise,
	gint   climbing
);

/**
 * lf_parkour_vault_duration:
 * @rise: the lip's height over the feet
 * @jumping: the Jumping skill, clamped to 0..100
 *
 * Returns: the seconds a vault takes: (0.22 + 0.12 rise) (1.2 - 0.3
 *   jumping / 100)
 */
gfloat
lf_parkour_vault_duration(
	gfloat rise,
	gint   jumping
);

/**
 * lf_parkour_leap_side_reach:
 * @jumping: the Jumping skill, clamped to 0..100
 *
 * Returns: how far along the wall a side leap reaches a hold (1.5 to 2.5)
 */
gfloat
lf_parkour_leap_side_reach(gint jumping);

/**
 * lf_parkour_leap_up_reach:
 * @jumping: the Jumping skill, clamped to 0..100
 *
 * Returns: how far over the held lip an up leap reaches (1.0 to 1.8)
 */
gfloat
lf_parkour_leap_up_reach(gint jumping);

/**
 * lf_parkour_leap_speed:
 * @jumping: the Jumping skill, clamped to 0..100
 *
 * Returns: a leap to a hold flies its path at this pace (4 to 6 units
 *   per second)
 */
gfloat
lf_parkour_leap_speed(gint jumping);

/**
 * lf_parkour_eject_launch:
 * @jumping: the Jumping skill, clamped to 0..100
 * @out_speed: (out): speed out from the wall (3.5 to 5.5)
 * @up_speed: (out): speed up (3 to 4.5)
 *
 * The leap off a wall.
 */
void
lf_parkour_eject_launch(
	gint    jumping,
	gfloat *out_speed,
	gfloat *up_speed
);

/**
 * lf_parkour_run_leap_distance:
 * @jumping: the Jumping skill, clamped to 0..100
 *
 * Returns: the running leap's distance to a landing level with the
 *   take-off (4 at Jumping 0 to 7 at 100; the plain running jump goes
 *   about 3.4 to 4.6)
 */
gfloat
lf_parkour_run_leap_distance(gint jumping);

/**
 * lf_parkour_run_leap_launch:
 * @jumping: the Jumping skill, clamped to 0..100
 * @gravity: downward acceleration
 * @along: (out): speed along the run
 * @up: (out): speed up (the apex 0.45 to 0.8 over the take-off)
 *
 * The running leap's launch: its apex and distance are the law, the
 * speeds follow under @gravity.
 */
void
lf_parkour_run_leap_launch(
	gint    jumping,
	gfloat  gravity,
	gfloat *along,
	gfloat *up
);

/* ------------------------------------------------------------------ */
/* The sensors                                                          */

/**
 * lf_parkour_capsule_fits:
 * @world: the collision world
 * @feet: (array fixed-size=3): capsule bottom
 * @radius: capsule radius
 * @height: capsule height
 *
 * Whether a capsule at @feet overlaps nothing (lifted a hair so a floor
 * it rests on does not count).
 *
 * Returns: %TRUE when the body fits there
 */
gboolean
lf_parkour_capsule_fits(
	LfCollisionWorld *world,
	const gfloat     *feet,
	gfloat            radius,
	gfloat            height
);

/**
 * lf_parkour_path_clear:
 * @world: the collision world
 * @from: (array fixed-size=3): the feet where the move starts (not tested:
 *   the body stands there)
 * @mid: (array fixed-size=3): the first leg's end
 * @to: (array fixed-size=3): the second leg's end
 * @arc: how high the second leg arcs over its straight line
 * @radius: the body's radius
 * @height: the body's height through the move
 *
 * Whether the body fits at every point of the move at least every 0.08
 * (under a quarter of the radius, so nothing the path crosses slips
 * between two points).
 *
 * Returns: %TRUE when the whole way is clear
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
);

/**
 * lf_parkour_sense_ledge:
 * @world: the collision world
 * @feet: (array fixed-size=3): the body's feet
 * @direction: (array fixed-size=3): the look, level (Y is ignored)
 * @radius: the body's radius
 * @height: the body's standing height
 * @low: the lowest lip over the feet to consider
 * @high: the highest (the reach)
 * @out: (out caller-allocates): the answer
 *
 * The ledge sensor: level rays from the axis every 0.1 up the band find
 * the lowest face within the radius + 0.5 that the look meets within 50
 * degrees of square; the scan climbs on to the first rung that is open
 * past the face; a ray down just past the face from there finds the top
 * at the edge (within 50 degrees of level); down rays walk the top away
 * from the face to measure its depth; the landing is the radius + 0.12
 * past the face (or the middle of a top 0.28 to 0.52 deep) where the
 * body fits standing, else crouched; and the whole way up and over is
 * proven clear every 0.08.  On the ground a face whose floor in front
 * stands higher than the feet is a stair's riser.
 *
 * Returns: %TRUE when a lip was found (@out->result is
 *   %LF_LEDGE_RESULT_LIP)
 */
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
);

/**
 * lf_parkour_hang_feet:
 * @ledge: a found lip
 * @radius: the body's radius
 * @feet: (out caller-allocates) (array fixed-size=3): the feet of a body
 *   hanging under it, %LF_PARKOUR_HANG_DROP under the lip and the radius
 *   + 0.04 off the face
 */
void
lf_parkour_hang_feet(
	const LfLedge *ledge,
	gfloat         radius,
	gfloat        *feet
);

/**
 * lf_parkour_sense_grip:
 * @world: the collision world
 * @face: (array fixed-size=3): a point near the face, at about the lip's
 *   height
 * @normal: (array fixed-size=3): the face's normal, level, out of the wall
 * @lip_y: the lip's height to look about (within 0.15)
 * @radius: the body's radius
 * @height: the body's standing height
 * @out: (out caller-allocates): the hold
 *
 * A hand-hold for a hanging body: the face under @lip_y, a top over it,
 * and room for the body to hang under it (#LfLedge.hang_fits).  The
 * shimmy, the leaps and the climb down ask it.
 *
 * Returns: %TRUE when a hold with room to hang was found
 */
gboolean
lf_parkour_sense_grip(
	LfCollisionWorld *world,
	const gfloat     *face,
	const gfloat     *normal,
	gfloat            lip_y,
	gfloat            radius,
	gfloat            height,
	LfLedge          *out
);

/**
 * lf_parkour_sense_edge:
 * @world: the collision world
 * @feet: (array fixed-size=3): the body's feet, standing on a top
 * @direction: (array fixed-size=3): the way the body moves, level
 * @radius: the body's radius
 * @height: the body's standing height
 * @out: (out caller-allocates): the hold under the edge
 *
 * The climb down: the floor ends within the body's front + 0.35 along
 * @direction over a drop of more than 1 (floor rays start 0.5 over the
 * feet, so a low rim at the edge counts as floor and the lip is its
 * top); the edge is bisected; the face under it (facing out along
 * @direction) holds a hang with room.
 *
 * Returns: %TRUE when there is an edge to lower over into a hang
 */
gboolean
lf_parkour_sense_edge(
	LfCollisionWorld *world,
	const gfloat     *feet,
	const gfloat     *direction,
	gfloat            radius,
	gfloat            height,
	LfLedge          *out
);

/**
 * lf_parkour_sense_drop:
 * @world: the collision world
 * @feet: (array fixed-size=3): the body's feet
 * @direction: (array fixed-size=3): the way the body runs, level
 * @radius: the body's radius
 * @ahead: how far past the body's front to look
 *
 * The running leap's edge: does the floor break (a drop of more than 1
 * from the last floor sample) within @ahead of the front?
 *
 * Returns: %TRUE at an edge
 */
gboolean
lf_parkour_sense_drop(
	LfCollisionWorld *world,
	const gfloat     *feet,
	const gfloat     *direction,
	gfloat            radius,
	gfloat            ahead
);

G_END_DECLS

#endif /* LF_PARKOUR_H */
