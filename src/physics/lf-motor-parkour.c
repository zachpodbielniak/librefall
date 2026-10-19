/*
 * lf-motor-parkour.c - the player motor's parkour moves
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M10 (U10.4).  The motor side of parkour, ported from Daggerfall
 * Online's Parkour-Arc (src/player/motor.js `_parkourStep` and the move
 * planners of src/player/parkour.js; Copyright (c) 2026 Lattymoy, MIT
 * License, full notice in docs/licenses.org): "Jump is the grab" (Jump
 * near a lip mantles, clambers or vaults; Jump held in the air catches;
 * Forward climbs up from a hang; Crouch lets go), "skill scales it" (no
 * move is gated: the Climbing skill sets reach, pace, grip and the
 * falls a catch holds, the Jumping skill the vault and the leaps),
 * "free-climb on grip" (sheer walls drain the grip and Fatigue in place
 * of the classic re-rolls) and leaps of their own.
 *
 * A move is scripted, not physics: the sensors prove the whole path
 * clear before it starts (lf-parkour.c), and the body is placed on it
 * every step (movePoint: up the face, then over with a small arc).  The
 * hang and the free climb hold the body on the wall without gravity.
 * Everything here runs only while lf_player_motor_set_parkour() gave
 * the motor some flags; with none the classic motors are untouched.
 * See docs/physics/parkour.org.
 */

#include "librefall.h"
#include "physics/lf-physics-private.h"
#include "physics/lf-player-motor-private.h"

#include <math.h>
#include <string.h>

#define R                  (LF_PLAYER_MOTOR_RADIUS)
#define STAND              (LF_PLAYER_MOTOR_STANDING_HEIGHT)
#define CROUCH             (LF_PLAYER_MOTOR_CROUCH_HEIGHT)
/* parkour.js numbers the motor uses */
#define AIR_LOW            (0.25f)
#define LEAP_REACH         (0.25f)   /* magnetism: a flight's catch reaches further */
#define UP_GAP             (0.04f)
#define VAULT_CLEAR        (0.08f)
#define VAULT_EXIT_VY      (1.0f)
#define VAULT_EXIT_MIN     (3.5f)
#define SAFE_DROP          (5.0f)
#define OVER_DROP          (1.5f)
#define OVER_EXIT          (0.8f)
#define CATCH_S            (0.15f)
#define CORNER_S           (0.45f)
#define HAND_SPAN          (0.25f)
#define FACE_FOLLOW        (0.8660254f)   /* cos 30 */
#define FACING_DOT         (0.6427876f)   /* cos 50 */
#define GRIP_REST          (0.5f)
#define GRIP_REGEN_S       (2.5f)
#define GRIP_MIN           (0.05f)
#define LEAP_GRIP          (0.1f)
#define CLIMB_MIN          (0.7f)
#define CLIMB_MAX          (1.3f)
#define START_MIN_S        (0.6f)
#define START_MAX_S        (0.3f)
#define LOWER_MIN_S        (1.0f)
#define LOWER_MAX_S        (0.6f)
#define LOWER_SPLIT        (0.4f)
#define CONTACT            (0.15f)
#define LEAP_ARC           (0.25f)
#define LEAP_SCAN          (0.1f)
#define LIP_FOLLOW         (0.15f)
#define RUNLEAP_EDGE       (1.2f)
#define COYOTE_S           (0.15f)
#define QUIET_S            (0.05f)   /* three steps at 60 Hz */
#define EJECT_QUIET_S      (0.35f)   /* the wall just left is not caught again */
#define JUMP_MIN_GROUNDED  (0.1f)
#define CLIMB_GROUND       (0.12f)
/* ClimbingMotor's chance to start a climb (lf-motor-climb.c START_CLIMB_CHANCE) */
#define START_CLIMB_CHANCE (70)
/* gaps (G10): the crack scan, the eave shimmy and the wall run */
#define CRACK_DEPTH        (0.05f)   /* a seam or a recess at least this deep */
#define CRACK_REACH        (0.35f)   /* the hands' reach to either side */
#define CRACK_SPEED        (1.2f)    /* the climb's pace with a hand in a crack */
#define EAVE_EDGE_SPAN     (0.3f)    /* the eave's edge searched this far in and out */
#define EAVE_EDGE_RISE     (0.35f)   /* an eave's edge rises or falls at most this a step (a rake) */
#define EAVE_EDGE_BISECT   (7)
#define WALLRUN_MIN_SPEED  (3.0f)    /* m/s along the wall to start */
#define WALLRUN_SIDE       (0.45f)   /* the wall beside the body within this */
#define WALLRUN_ALONG      (0.5735764f) /* sin 35: the run's way at most 35 degrees off the wall */
#define WALLRUN_GRAVITY    (0.35f)   /* the share of gravity on the wall */
#define WALLRUN_LIFT       (1.2f)    /* m/s up as the feet take the wall */
#define WALLRUN_MIN_S      (0.6f)    /* the run's length at Jumping 0 .. */
#define WALLRUN_MAX_S      (1.4f)    /* .. and at 100 */
#define WALLRUN_KICK_OUT   (3.5f)    /* a kick off the wall: out .. */
#define WALLRUN_KICK_UP    (4.5f)    /* .. and up */
/*
 * Fatigue: a move costs a jump's loss (PlayerEntity's JumpingFatigueLoss);
 * holding on by the hands costs a climbing minute's loss every second
 * (half while a free climber rests on the wall) - so a fresh body's
 * grip clock runs out long before its Fatigue, and a spent one lets go.
 */
#define MOVE_FATIGUE       ((gfloat)LF_FORMULAS_FATIGUE_LOSS_JUMPING)
#define HOLD_FATIGUE_S     ((gfloat)LF_FORMULAS_FATIGUE_LOSS_CLIMBING)

/* ------------------------------------------------------------------ */
/* small helpers                                                       */

static gfloat
lerpf(
	gfloat a,
	gfloat b,
	gfloat t
){
	return a + (b - a) * t;
}

static gfloat
smooth(gfloat t)
{
	t = CLAMP(t, 0.0f, 1.0f);
	return t * t * (3.0f - 2.0f * t);
}

/* the Climbing skill the moves read: live Climbing + the race bonus,
 * doubled under the Climbing effect, held to 0..100 (parkourSkill) */
static gint
climb_skill(LfPlayerMotor *self)
{
	gint s;

	s = self->abilities.climbing + self->abilities.climbing_bonus;
	if ((self->magic & LF_ENTITY_EFFECT_FLAGS_ENHANCED_CLIMBING) != 0)
		s *= 2;
	return CLAMP(s, 0, 100);
}

static gint
jump_skill(LfPlayerMotor *self)
{
	return CLAMP(self->abilities.jumping, 0, 100);
}

static gfloat
fatigue_share(LfPlayerMotor *self)
{
	if (self->fatigue < 0 || self->max_fatigue <= 0)
		return 1.0f;
	return CLAMP((gfloat)self->fatigue / (gfloat)self->max_fatigue, 0.0f, 1.0f);
}

static gboolean
fatigue_spent(LfPlayerMotor *self)
{
	return self->fatigue >= 0 && self->max_fatigue > 0 && self->fatigue <= 0;
}

static void
look_dir(
	gfloat  yaw,
	gfloat *out
){
	gfloat right[3];

	lf_motor_heading_vectors(yaw, out, right);
}

/* the hands' right along a face with normal n (the body facing -n) */
static void
hands_right(
	const gfloat *n,
	gfloat       *out
){
	out[0] = n[2];
	out[1] = 0.0f;
	out[2] = -n[0];
}

static void
set_state(
	LfPlayerMotor  *self,
	LfParkourState  state
){
	LfParkourState old;

	if (self->parkour == state)
		return;
	old = self->parkour;
	self->parkour = state;
	g_signal_emit(self, lf_player_motor_signals[LF_MOTOR_SIGNAL_PARKOUR_CHANGED], 0, (gint)old, (gint)state);
}

/* bills Fatigue: whole points go out through LfPlayerMotor::parkour-fatigue */
static void
bill(
	LfPlayerMotor *self,
	gfloat         amount
){
	gint whole;

	if (!isfinite(amount) || amount <= 0.0f)
		return;
	self->pk_fatigue_owed += amount;
	whole = (gint)self->pk_fatigue_owed;
	if (whole <= 0)
		return;
	self->pk_fatigue_owed -= (gfloat)whole;
	if (self->fatigue >= 0)
		self->fatigue = MAX(0, self->fatigue - whole);
	g_signal_emit(self, lf_player_motor_signals[LF_MOTOR_SIGNAL_PARKOUR_FATIGUE], 0, whole);
}

static void
tally(
	LfPlayerMotor *self,
	LfSkill        skill
){
	g_signal_emit(self, lf_player_motor_signals[LF_MOTOR_SIGNAL_SKILL_USED], 0, (gint)skill);
}

/* the body's capsule at feet fits (no collision world: always) */
static gboolean
fits(
	LfPlayerMotor *self,
	const gfloat  *feet,
	gfloat         height
){
	return self->collision == NULL || lf_parkour_capsule_fits(self->collision, feet, R, height);
}

/* ------------------------------------------------------------------ */
/* scripted moves (parkour.js movePoint)                               */

static void
start_move(
	LfPlayerMotor  *self,
	LfParkourState  state,
	const gfloat   *up,
	const gfloat   *to,
	gfloat          split,
	gfloat          arc,
	gfloat          duration,
	gboolean        crouch,
	LfParkourState  then,
	const LfLedge  *next,
	const gfloat   *exit
){
	memcpy(self->pk_from, self->feet, sizeof(self->pk_from));
	memcpy(self->pk_up, up, sizeof(self->pk_up));
	memcpy(self->pk_to, to, sizeof(self->pk_to));
	self->pk_split = CLAMP(split, 0.0f, 1.0f);
	self->pk_arc = arc;
	self->pk_time = 0.0f;
	self->pk_duration = MAX(duration, 0.05f);
	self->pk_crouch = crouch;
	self->pk_then = then;
	self->pk_moving = TRUE;
	self->pk_chain = FALSE;
	if (next != NULL)
		self->pk_next = *next;
	self->pk_has_exit = exit != NULL;
	if (exit != NULL)
		memcpy(self->pk_exit, exit, sizeof(self->pk_exit));
	/* no fall, no momentum: the move owns the body */
	lf_motor_cancel_movement(self);
	self->grounded = FALSE;
	self->grounded_time = 0.0f;
	self->crouched = crouch;
	self->height = crouch ? CROUCH : STAND;
	self->pk_wall_timer = 0.0f;
	set_state(self, state);
}

static void
move_point(
	LfPlayerMotor *self,
	gfloat         t,
	gfloat        *out
){
	guint k;

	t = CLAMP(t, 0.0f, 1.0f);
	if (self->pk_split > 0.0f && t < self->pk_split) {
		gfloat u;

		u = smooth(t / self->pk_split);
		for (k = 0; k < 3; k++)
			out[k] = lerpf(self->pk_from[k], self->pk_up[k], u);
	} else {
		gfloat u;
		gfloat v;

		v = self->pk_split < 1.0f ? (t - self->pk_split) / (1.0f - self->pk_split) : 1.0f;
		u = smooth(v);
		for (k = 0; k < 3; k++)
			out[k] = lerpf(self->pk_split > 0.0f ? self->pk_up[k] : self->pk_from[k], self->pk_to[k], u);
		out[1] += self->pk_arc * sinf(v * (gfloat)G_PI);
	}
}

/* lets go of whatever parkour held: the body falls from here */
static void
let_go(LfPlayerMotor *self)
{
	self->pk_moving = FALSE;
	memset(self->move, 0, sizeof(self->move));
	self->grounded = FALSE;
	self->grounded_time = 0.0f;
	self->jumping = FALSE;
	self->falling = TRUE;
	self->fall_start = self->feet[1];
	self->pk_wall_timer = 0.0f;
	set_state(self, LF_PARKOUR_STATE_NONE);
}

/* one step of a scripted move; its end hands over to what follows */
static void
step_move(
	LfPlayerMotor *self,
	gfloat         delta
){
	gfloat t;

	self->pk_time += delta;
	t = self->pk_time / self->pk_duration;
	move_point(self, t, self->feet);
	memset(self->move, 0, sizeof(self->move));
	if (t < 1.0f)
		return;

	memcpy(self->feet, self->pk_to, sizeof(self->feet));
	self->pk_moving = FALSE;
	if (self->pk_chain) {
		gfloat to[3];
		gfloat duration;

		/* the second leg: down from over the parapet into the hang */
		memcpy(to, self->pk_chain_to, sizeof(to));
		duration = self->pk_chain_duration;
		start_move(self, LF_PARKOUR_STATE_LOWER, to, to, 1.0f, 0.0f, duration, FALSE,
		           LF_PARKOUR_STATE_HANG, NULL, NULL);
		return;
	}
	switch (self->pk_then) {
	case LF_PARKOUR_STATE_HANG:
		self->pk_hold = self->pk_next;
		self->crouched = FALSE;
		self->height = STAND;
		set_state(self, LF_PARKOUR_STATE_HANG);
		break;
	case LF_PARKOUR_STATE_CLIMB:
		self->pk_hold = self->pk_next;
		set_state(self, LF_PARKOUR_STATE_CLIMB);
		break;
	case LF_PARKOUR_STATE_NONE:
	case LF_PARKOUR_STATE_MANTLE:
	case LF_PARKOUR_STATE_CLAMBER:
	case LF_PARKOUR_STATE_VAULT:
	case LF_PARKOUR_STATE_LOWER:
	case LF_PARKOUR_STATE_LEAP:
	case LF_PARKOUR_STATE_FLIGHT:
	default:
		if (self->pk_has_exit) {
			/* a vault or a clamber leaves with its momentum and falls on */
			memcpy(self->move, self->pk_exit, sizeof(self->move));
			self->grounded = FALSE;
			self->jumping = self->move[1] > 0.0f;
			self->falling = TRUE;
			self->fall_start = self->feet[1];
		} else {
			/* a mantle stands (or crouches) on the top */
			self->grounded = TRUE;
			self->grounded_time = 0.0f;
			self->falling = FALSE;
			self->jumping = FALSE;
			self->fall_start = self->feet[1];
			self->crouched = self->pk_crouch;
			self->height = self->pk_crouch ? CROUCH : STAND;
			self->plane_y = self->feet[1];
		}
		set_state(self, LF_PARKOUR_STATE_NONE);
		break;
	}
}

/* ------------------------------------------------------------------ */
/* planning                                                            */

/* over a thin top: the up and over points and the floor behind (senseOver) */
static gboolean
plan_over(
	LfPlayerMotor *self,
	const LfLedge *ledge,
	gfloat         max_drop,
	gfloat        *up,
	gfloat        *over
){
	gfloat into[3];
	gfloat floor_y;
	gfloat past;

	if (self->collision == NULL || ledge->depth >= LF_PARKOUR_VAULT_DEPTH)
		return FALSE;
	into[0] = -ledge->normal[0];
	into[2] = -ledge->normal[2];
	past = ledge->depth + R + 0.1f;
	up[0] = ledge->face[0] + ledge->normal[0] * (R + UP_GAP);
	up[1] = MAX(self->feet[1], ledge->lip_y) + VAULT_CLEAR;
	up[2] = ledge->face[2] + ledge->normal[2] * (R + UP_GAP);
	over[0] = ledge->face[0] + into[0] * past;
	over[1] = ledge->lip_y + VAULT_CLEAR;
	over[2] = ledge->face[2] + into[2] * past;
	/* a floor behind within the drop the move allows */
	if (!lf_collision_world_probe_ground(self->collision, over, max_drop + VAULT_CLEAR, &floor_y))
		return FALSE;
	if (floor_y > ledge->lip_y - 0.05f)
		return FALSE;
	return lf_parkour_path_clear(self->collision, self->feet, up, over, 0.1f, R, STAND);
}

static void
start_mantle(
	LfPlayerMotor *self,
	const LfLedge *ledge
){
	gfloat up[3];
	gfloat split;

	up[0] = ledge->face[0] + ledge->normal[0] * (R + UP_GAP);
	up[1] = MAX(self->feet[1], ledge->lip_y) + UP_GAP;
	up[2] = ledge->face[2] + ledge->normal[2] * (R + UP_GAP);
	/* the rise takes 45-75 % of the time, more the higher the lip */
	split = 0.45f + 0.3f * CLAMP(ledge->height / LF_PARKOUR_REACH_MAX, 0.0f, 1.0f);
	start_move(self, LF_PARKOUR_STATE_MANTLE, up, ledge->landing, split, 0.03f,
	           lf_parkour_mantle_duration(ledge->height, climb_skill(self)), ledge->crouch,
	           LF_PARKOUR_STATE_NONE, NULL, NULL);
	tally(self, LF_SKILL_CLIMBING);
	bill(self, MOVE_FATIGUE);
}

static gboolean
try_vault(
	LfPlayerMotor *self,
	const LfLedge *ledge
){
	gfloat up[3];
	gfloat over[3];
	gfloat exit[3];
	gfloat speed;

	if ((self->parkour_flags & LF_PARKOUR_VAULT) == 0 || ledge->height > LF_PARKOUR_VAULT_MAX ||
	    !plan_over(self, ledge, SAFE_DROP, up, over))
		return FALSE;
	/* the body leaves with its momentum along the wall's normal and a little rise */
	speed = MAX(self->speed, VAULT_EXIT_MIN);
	exit[0] = -ledge->normal[0] * speed;
	exit[1] = VAULT_EXIT_VY;
	exit[2] = -ledge->normal[2] * speed;
	start_move(self, LF_PARKOUR_STATE_VAULT, up, over, 0.4f, 0.1f,
	           lf_parkour_vault_duration(ledge->height, jump_skill(self)), FALSE,
	           LF_PARKOUR_STATE_NONE, NULL, exit);
	tally(self, LF_SKILL_JUMPING);
	bill(self, MOVE_FATIGUE);
	return TRUE;
}

static gboolean
try_clamber(
	LfPlayerMotor *self,
	const LfLedge *ledge,
	gfloat         max_drop
){
	gfloat up[3];
	gfloat over[3];
	gfloat exit[3];

	/*
	 * the floor behind within @max_drop under the lip: Parkour-Arc's
	 * step-down (1.5), or (when nothing better takes the top) deeper but
	 * within the fall that never hurts (Daggerfall's city walls drop 1.6
	 * from the coping to the wall walk): the body falls the rest
	 */
	if ((self->parkour_flags & LF_PARKOUR_MANTLE) == 0 || !plan_over(self, ledge, max_drop, up, over))
		return FALSE;
	exit[0] = -ledge->normal[0] * OVER_EXIT;
	exit[1] = 0.0f;
	exit[2] = -ledge->normal[2] * OVER_EXIT;
	start_move(self, LF_PARKOUR_STATE_CLAMBER, up, over, 0.55f, 0.1f,
	           lf_parkour_mantle_duration(ledge->height, climb_skill(self)), FALSE,
	           LF_PARKOUR_STATE_NONE, NULL, exit);
	tally(self, LF_SKILL_CLIMBING);
	bill(self, MOVE_FATIGUE);
	return TRUE;
}

/*
 * senseOverHang (CLIMB-DOWN): over a thin top whose far side drops
 * further than the clamber takes (a city wall's inner parapet over the
 * town): up and over it, then lowered into a hang from its far edge,
 * facing back at it.  The far face is found by a level ray back toward
 * the top from past its far edge; its hold must have room to hang.
 */
static gboolean
try_over_hang(
	LfPlayerMotor *self,
	const LfLedge *ledge
){
	static const gfloat rises[] = { 0.0f, 0.25f, 0.5f };
	LfCollisionHit hit;
	LfLedge grip;
	gfloat into[3];
	gfloat origin[3];
	gfloat far[3];
	gfloat n2[3];
	gfloat up[3];
	gfloat over[3];
	gfloat hang[3];
	gfloat len;
	gboolean held;
	guint i;

	if (self->collision == NULL || (self->parkour_flags & LF_PARKOUR_HANG) == 0 ||
	    (self->parkour_flags & LF_PARKOUR_CLIMB_DOWN) == 0 || ledge->depth >= LF_PARKOUR_VAULT_DEPTH ||
	    self->pk_grip < GRIP_MIN)
		return FALSE;
	into[0] = -ledge->normal[0];
	into[1] = 0.0f;
	into[2] = -ledge->normal[2];
	/* the far face: back toward the top from 0.6 past its far edge */
	origin[0] = ledge->face[0] + into[0] * (ledge->depth + 0.6f);
	origin[1] = ledge->lip_y - 0.1f;
	origin[2] = ledge->face[2] + into[2] * (ledge->depth + 0.6f);
	if (!lf_collision_world_raycast_solid(self->collision, origin, ledge->normal, ledge->depth + 1.1f, &hit) ||
	    fabsf(hit.normal[1]) > 0.5f)
		return FALSE;
	len = sqrtf(hit.normal[0] * hit.normal[0] + hit.normal[2] * hit.normal[2]);
	if (len < 1e-4f)
		return FALSE;
	n2[0] = hit.normal[0] / len;
	n2[1] = 0.0f;
	n2[2] = hit.normal[2] / len;
	if (n2[0] * into[0] + n2[2] * into[2] < 0.0f) {
		n2[0] = -n2[0];
		n2[2] = -n2[2];
	}
	if (n2[0] * into[0] + n2[2] * into[2] < FACING_DOT)
		return FALSE;
	far[0] = hit.position[0];
	far[1] = ledge->lip_y;
	far[2] = hit.position[2];
	held = FALSE;
	for (i = 0; i < G_N_ELEMENTS(rises) && !held; i++)
		held = lf_parkour_sense_grip(self->collision, far, n2, ledge->lip_y + rises[i], R, STAND, &grip);
	if (!held)
		return FALSE;
	lf_parkour_hang_feet(&grip, R, hang);
	up[0] = ledge->face[0] + ledge->normal[0] * (R + UP_GAP);
	up[1] = MAX(self->feet[1], MAX(ledge->lip_y, grip.lip_y)) + VAULT_CLEAR;
	up[2] = ledge->face[2] + ledge->normal[2] * (R + UP_GAP);
	over[0] = hang[0];
	over[1] = up[1];
	over[2] = hang[2];
	if (!lf_parkour_path_clear(self->collision, self->feet, up, over, 0.1f, R, STAND) ||
	    !lf_parkour_path_clear(self->collision, over, over, hang, 0.0f, R, STAND))
		return FALSE;
	start_move(self, LF_PARKOUR_STATE_CLAMBER, up, over, 0.55f, 0.1f,
	           lf_parkour_mantle_duration(ledge->height, climb_skill(self)), FALSE,
	           LF_PARKOUR_STATE_HANG, &grip, NULL);
	self->pk_chain = TRUE;
	memcpy(self->pk_chain_to, hang, sizeof(hang));
	self->pk_chain_duration = lerpf(LOWER_MIN_S, LOWER_MAX_S, (gfloat)climb_skill(self) / 100.0f) *
	                          (1.0f - LOWER_SPLIT);
	tally(self, LF_SKILL_CLIMBING);
	bill(self, MOVE_FATIGUE);
	return TRUE;
}

/* the catch: pulled into the hang under the lip in CATCH_S */
static gboolean
try_hang(
	LfPlayerMotor *self,
	const LfLedge *ledge,
	gfloat         duration
){
	gfloat hang[3];

	if ((self->parkour_flags & LF_PARKOUR_HANG) == 0 || !ledge->hang_fits ||
	    self->pk_grip < GRIP_MIN)
		return FALSE;
	lf_parkour_hang_feet(ledge, R, hang);
	if (self->collision != NULL &&
	    !lf_parkour_path_clear(self->collision, self->feet, hang, hang, 0.0f, R, STAND))
		return FALSE;
	start_move(self, LF_PARKOUR_STATE_HANG, hang, hang, 1.0f, 0.0f, duration, FALSE,
	           LF_PARKOUR_STATE_HANG, ledge, NULL);
	tally(self, LF_SKILL_CLIMBING);
	return TRUE;
}

/* Jump on the ground (or a script's request): mantle, vault, clamber or hang */
static gboolean
try_ground_moves(
	LfPlayerMotor      *self,
	const LfMotorInput *input
){
	LfLedge ledge;
	gfloat dir[3];
	gfloat reach;

	if (self->collision == NULL ||
	    (self->parkour_flags & (LF_PARKOUR_MANTLE | LF_PARKOUR_VAULT | LF_PARKOUR_HANG)) == 0)
		return FALSE;
	look_dir(input->yaw, dir);
	reach = lf_parkour_reach(climb_skill(self), self->abilities.overencumbered);
	if (!lf_parkour_sense_ledge(self->collision, self->feet, dir, R, STAND, LF_PLAYER_MOTOR_STEP_HEIGHT,
	                            reach, &ledge))
		return FALSE;
	if (input->forward > 0.0f && ledge.depth < LF_PARKOUR_VAULT_DEPTH && try_vault(self, &ledge))
		return TRUE;
	if ((self->parkour_flags & LF_PARKOUR_MANTLE) != 0 && ledge.can_stand) {
		start_mantle(self, &ledge);
		return TRUE;
	}
	if (ledge.depth < LF_PARKOUR_VAULT_DEPTH &&
	    (try_clamber(self, &ledge, OVER_DROP) || try_over_hang(self, &ledge) ||
	     try_clamber(self, &ledge, SAFE_DROP)))
		return TRUE;
	if (ledge.height >= LF_PARKOUR_HANG_LOW && try_hang(self, &ledge, CATCH_S * 2.0f))
		return TRUE;
	return FALSE;
}

/* Jump held in the air (or a flight): a lip coming into reach is caught */
static gboolean
try_catch(
	LfPlayerMotor      *self,
	const LfMotorInput *input
){
	LfLedge ledge;
	gfloat dir[3];
	gfloat reach;

	if (self->collision == NULL ||
	    (self->parkour_flags & (LF_PARKOUR_MANTLE | LF_PARKOUR_HANG)) == 0)
		return FALSE;
	/* a hard catch holds only the falls the skill holds */
	if (self->falling && self->fall_start - self->feet[1] > lf_parkour_catch_hold(climb_skill(self)))
		return FALSE;
	look_dir(input->yaw, dir);
	reach = lf_parkour_reach(climb_skill(self), self->abilities.overencumbered) + LF_PARKOUR_AIR_REACH +
	        (self->parkour == LF_PARKOUR_STATE_FLIGHT ? LEAP_REACH : 0.0f);
	if (!lf_parkour_sense_ledge(self->collision, self->feet, dir, R, STAND, AIR_LOW, reach, &ledge))
		return FALSE;
	/* a lip at the chest or higher is held, unless Forward climbs straight on over it */
	if (ledge.height >= LF_PARKOUR_HANG_LOW &&
	    !(input->forward > 0.0f && ledge.can_stand && (self->parkour_flags & LF_PARKOUR_MANTLE) != 0) &&
	    try_hang(self, &ledge, CATCH_S))
		return TRUE;
	if ((self->parkour_flags & LF_PARKOUR_MANTLE) != 0 && ledge.can_stand) {
		start_mantle(self, &ledge);
		return TRUE;
	}
	self->pk_quiet = QUIET_S;
	return FALSE;
}

/* from the hang or the free climb's top: up over the lip held */
static gboolean try_eave_mantle(LfPlayerMotor *self);

static gboolean
try_climb_up(LfPlayerMotor *self)
{
	LfLedge ledge;
	gfloat into[3];

	if (self->collision == NULL || (self->parkour_flags & LF_PARKOUR_MANTLE) == 0)
		return FALSE;
	if (self->pk_hold.eave)
		return try_eave_mantle(self);
	into[0] = -self->pk_hold.normal[0];
	into[1] = 0.0f;
	into[2] = -self->pk_hold.normal[2];
	if (!lf_parkour_sense_ledge(self->collision, self->feet, into, R, STAND, AIR_LOW,
	                            LF_PARKOUR_HANG_DROP + LIP_FOLLOW + 0.1f, &ledge))
		return FALSE;
	if (ledge.can_stand) {
		start_mantle(self, &ledge);
		return TRUE;
	}
	return try_clamber(self, &ledge, OVER_DROP) || try_over_hang(self, &ledge) ||
	       try_clamber(self, &ledge, SAFE_DROP);
}

/* ------------------------------------------------------------------ */
/* leaps (CLIMB3)                                                       */

static void
eject(LfPlayerMotor *self)
{
	gfloat out;
	gfloat up;
	const gfloat *n;

	lf_parkour_eject_launch(jump_skill(self), &out, &up);
	n = self->pk_hold.normal;
	let_go(self);
	self->move[0] = n[0] * out;
	self->move[1] = up;
	self->move[2] = n[2] * out;
	self->jumping = TRUE;
	self->pk_grip = MAX(0.0f, self->pk_grip - LEAP_GRIP);
	self->pk_quiet = EJECT_QUIET_S;
	set_state(self, LF_PARKOUR_STATE_FLIGHT);
	tally(self, LF_SKILL_JUMPING);
	bill(self, MOVE_FATIGUE);
}

/* a leap's move into a hold the search found */
static void
start_leap(
	LfPlayerMotor *self,
	const LfLedge *grip,
	gboolean       side
){
	gfloat to[3];
	gfloat mid[3];
	gfloat len;

	lf_parkour_hang_feet(grip, R, to);
	if (side) {
		mid[0] = 0.5f * (self->feet[0] + to[0]);
		mid[1] = MAX(self->feet[1], to[1]) + LEAP_ARC;
		mid[2] = 0.5f * (self->feet[2] + to[2]);
	} else {
		mid[0] = to[0];
		mid[1] = self->feet[1] + 0.25f * (to[1] - self->feet[1]);
		mid[2] = to[2];
	}
	len = sqrtf((mid[0] - self->feet[0]) * (mid[0] - self->feet[0]) +
	            (mid[1] - self->feet[1]) * (mid[1] - self->feet[1]) +
	            (mid[2] - self->feet[2]) * (mid[2] - self->feet[2])) +
	      sqrtf((to[0] - mid[0]) * (to[0] - mid[0]) + (to[1] - mid[1]) * (to[1] - mid[1]) +
	            (to[2] - mid[2]) * (to[2] - mid[2]));
	self->pk_grip = MAX(0.0f, self->pk_grip - LEAP_GRIP);
	start_move(self, LF_PARKOUR_STATE_LEAP, mid, to, side ? 0.5f : 0.3f, 0.0f,
	           0.15f + len / lf_parkour_leap_speed(jump_skill(self)), FALSE,
	           LF_PARKOUR_STATE_HANG, grip, NULL);
	tally(self, LF_SKILL_JUMPING);
	bill(self, MOVE_FATIGUE);
}

/* the way from the hang to a hold proven clear (an arc for a side leap) */
static gboolean
leap_clear(
	LfPlayerMotor *self,
	const LfLedge *grip,
	gboolean       side
){
	gfloat to[3];
	gfloat mid[3];

	lf_parkour_hang_feet(grip, R, to);
	if (side) {
		mid[0] = 0.5f * (self->feet[0] + to[0]);
		mid[1] = MAX(self->feet[1], to[1]) + LEAP_ARC;
		mid[2] = 0.5f * (self->feet[2] + to[2]);
	} else {
		mid[0] = to[0];
		mid[1] = self->feet[1] + 0.25f * (to[1] - self->feet[1]);
		mid[2] = to[2];
	}
	return lf_parkour_path_clear(self->collision, self->feet, mid, to, 0.0f, R, STAND);
}

/* senseLeapHold 'up': a lip over the one held, up the same face */
static gboolean
try_leap_up(LfPlayerMotor *self)
{
	gfloat reach;
	gfloat d;

	if (self->collision == NULL)
		return FALSE;
	reach = lf_parkour_leap_up_reach(jump_skill(self));
	for (d = 2.0f * LIP_FOLLOW; d - LIP_FOLLOW <= reach + 1e-4f; d += 2.0f * LIP_FOLLOW) {
		LfLedge grip;

		if (!lf_parkour_sense_grip(self->collision, self->pk_hold.face, self->pk_hold.normal,
		                           self->pk_hold.lip_y + d, R, STAND, &grip))
			continue;
		if (grip.lip_y <= self->pk_hold.lip_y + LIP_FOLLOW || grip.lip_y - self->pk_hold.lip_y > reach + 0.01f)
			continue;
		if (!leap_clear(self, &grip, FALSE))
			continue;
		start_leap(self, &grip, FALSE);
		return TRUE;
	}
	return FALSE;
}

/* senseLeapHold 'side': a hold along the wall past where the lip held ends */
static gboolean
try_leap_side(
	LfPlayerMotor *self,
	gfloat         side
){
	static const gfloat heights[] = { 0.0f, 0.3f, -0.3f, 0.6f, -0.6f, 0.9f, -0.9f };
	gfloat t[3];
	gfloat reach;
	gfloat runs;
	gfloat s;
	guint k;

	if (self->collision == NULL)
		return FALSE;
	hands_right(self->pk_hold.normal, t);
	for (k = 0; k < 3; k++)
		t[k] *= side;
	reach = lf_parkour_leap_side_reach(jump_skill(self));

	/* how far the held lip runs on unbroken: the shimmy's, not a leap's */
	runs = 0.0f;
	while (runs + HAND_SPAN <= reach) {
		LfLedge grip;
		gfloat at[3];

		at[0] = self->pk_hold.face[0] + t[0] * (runs + HAND_SPAN);
		at[1] = self->pk_hold.lip_y;
		at[2] = self->pk_hold.face[2] + t[2] * (runs + HAND_SPAN);
		if (!lf_parkour_sense_grip(self->collision, at, self->pk_hold.normal, self->pk_hold.lip_y, R, STAND,
		                           &grip))
			break;
		runs += HAND_SPAN;
	}

	for (s = 2.0f * HAND_SPAN; s <= reach + 1e-4f; s += LEAP_SCAN) {
		for (k = 0; k < G_N_ELEMENTS(heights); k++) {
			LfLedge grip;
			gfloat at[3];
			gfloat dy;

			dy = heights[k];
			if (fabsf(dy) > reach - s + 0.3f)
				continue;
			if (fabsf(dy) < LIP_FOLLOW && s <= runs + HAND_SPAN)
				continue;
			at[0] = self->pk_hold.face[0] + t[0] * s;
			at[1] = self->pk_hold.lip_y + dy;
			at[2] = self->pk_hold.face[2] + t[2] * s;
			if (!lf_parkour_sense_grip(self->collision, at, self->pk_hold.normal, self->pk_hold.lip_y + dy,
			                           R, STAND, &grip))
				continue;
			if (fabsf(grip.lip_y - self->pk_hold.lip_y) < LIP_FOLLOW && s <= runs + HAND_SPAN)
				continue;
			if (!leap_clear(self, &grip, TRUE))
				continue;
			start_leap(self, &grip, TRUE);
			return TRUE;
		}
	}
	return FALSE;
}

/* the running leap: a running Jump at an edge (or a beat after it) */
static gboolean
try_run_leap(
	LfPlayerMotor      *self,
	const LfMotorInput *input,
	gboolean            late
){
	gfloat dir[3];
	gfloat along;
	gfloat up;

	if ((self->parkour_flags & LF_PARKOUR_LEAPS) == 0 || self->collision == NULL ||
	    !input->run || input->forward <= 0.5f || self->crouched)
		return FALSE;
	look_dir(input->yaw, dir);
	if (!late && !lf_parkour_sense_drop(self->collision, self->feet, dir, R, RUNLEAP_EDGE))
		return FALSE;
	lf_parkour_run_leap_launch(jump_skill(self), LF_PLAYER_MOTOR_GRAVITY, &along, &up);
	self->move[0] = dir[0] * along;
	self->move[1] = up;
	self->move[2] = dir[2] * along;
	self->jumping = TRUE;
	self->grounded = FALSE;
	self->grounded_time = 0.0f;
	self->falling = TRUE;
	self->fall_start = self->feet[1];
	set_state(self, LF_PARKOUR_STATE_FLIGHT);
	tally(self, LF_SKILL_JUMPING);
	bill(self, MOVE_FATIGUE);
	return TRUE;
}

/* ------------------------------------------------------------------ */
/* the hang                                                            */

/* places the hanging body under a hold; FALSE when it does not fit */
static gboolean
hang_at(
	LfPlayerMotor *self,
	const LfLedge *grip
){
	gfloat feet[3];

	lf_parkour_hang_feet(grip, R, feet);
	if (!fits(self, feet, STAND))
		return FALSE;
	memcpy(self->feet, feet, sizeof(self->feet));
	self->pk_hold = *grip;
	return TRUE;
}

/* round an inside corner: a wall across the way the hands go */
static gboolean
shimmy_inside(
	LfPlayerMotor *self,
	const gfloat  *t,
	gfloat         dist
){
	LfCollisionHit hit;
	LfLedge grip;
	gfloat origin[3];
	gfloat n2[3];
	gfloat at[3];
	gfloat len;

	origin[0] = self->feet[0];
	origin[1] = self->pk_hold.lip_y - 0.3f;
	origin[2] = self->feet[2];
	if (!lf_collision_world_raycast_solid(self->collision, origin, t, R + HAND_SPAN + 0.1f + dist, &hit) ||
	    fabsf(hit.normal[1]) > 0.5f)
		return FALSE;
	len = sqrtf(hit.normal[0] * hit.normal[0] + hit.normal[2] * hit.normal[2]);
	if (len < 1e-4f)
		return FALSE;
	n2[0] = hit.normal[0] / len;
	n2[1] = 0.0f;
	n2[2] = hit.normal[2] / len;
	if (n2[0] * t[0] + n2[2] * t[2] > 0.0f) {
		n2[0] = -n2[0];
		n2[2] = -n2[2];
	}
	if (-(n2[0] * t[0] + n2[2] * t[2]) < FACING_DOT)
		return FALSE;
	/* the hold on the new face, the body's width off the old one */
	at[0] = hit.position[0] + self->pk_hold.normal[0] * (R + 0.1f);
	at[1] = self->pk_hold.lip_y;
	at[2] = hit.position[2] + self->pk_hold.normal[2] * (R + 0.1f);
	if (!lf_parkour_sense_grip(self->collision, at, n2, self->pk_hold.lip_y, R, STAND, &grip))
		return FALSE;
	{
		gfloat to[3];
		gfloat mid[3];

		lf_parkour_hang_feet(&grip, R, to);
		mid[0] = 0.5f * (self->feet[0] + to[0]);
		mid[1] = self->feet[1];
		mid[2] = 0.5f * (self->feet[2] + to[2]);
		if (!lf_parkour_path_clear(self->collision, self->feet, mid, to, 0.0f, R, STAND))
			return FALSE;
		start_move(self, LF_PARKOUR_STATE_HANG, mid, to, 0.5f, 0.0f, CORNER_S, FALSE,
		           LF_PARKOUR_STATE_HANG, &grip, NULL);
	}
	return TRUE;
}

/* round an outside corner: the face ends, its side runs on */
static gboolean
shimmy_outside(
	LfPlayerMotor *self,
	const gfloat  *t
){
	LfCollisionHit hit;
	LfLedge grip;
	gfloat origin[3];
	gfloat back[3];
	gfloat at[3];
	gfloat into[3];
	gfloat to[3];
	gfloat mid[3];
	gfloat corner[3];
	gfloat len;

	into[0] = -self->pk_hold.normal[0];
	into[1] = 0.0f;
	into[2] = -self->pk_hold.normal[2];
	/* from past the face's end, beside the wall, back along the lip */
	origin[0] = self->pk_hold.face[0] + t[0] * (HAND_SPAN + R) + into[0] * 0.25f;
	origin[1] = self->pk_hold.lip_y - 0.15f;
	origin[2] = self->pk_hold.face[2] + t[2] * (HAND_SPAN + R) + into[2] * 0.25f;
	back[0] = -t[0];
	back[1] = 0.0f;
	back[2] = -t[2];
	if (!lf_collision_world_raycast_solid(self->collision, origin, back, HAND_SPAN + R + 0.2f, &hit) ||
	    fabsf(hit.normal[1]) > 0.5f)
		return FALSE;
	len = sqrtf(hit.normal[0] * hit.normal[0] + hit.normal[2] * hit.normal[2]);
	if (len < 1e-4f || fabsf((hit.normal[0] * t[0] + hit.normal[2] * t[2]) / len) < FACING_DOT)
		return FALSE;
	/* the side face's hold, a body's width back from the corner */
	at[0] = hit.position[0] + into[0] * (R + 0.1f);
	at[1] = self->pk_hold.lip_y;
	at[2] = hit.position[2] + into[2] * (R + 0.1f);
	if (!lf_parkour_sense_grip(self->collision, at, t, self->pk_hold.lip_y, R, STAND, &grip))
		return FALSE;
	lf_parkour_hang_feet(&grip, R, to);
	/* the way round: out past the corner's diagonal */
	corner[0] = hit.position[0] - into[0] * 0.25f;
	corner[2] = hit.position[2] - into[2] * 0.25f;
	mid[0] = corner[0] + (self->pk_hold.normal[0] + t[0]) * 0.7071f * (R + 0.15f);
	mid[1] = self->feet[1];
	mid[2] = corner[2] + (self->pk_hold.normal[2] + t[2]) * 0.7071f * (R + 0.15f);
	if (!lf_parkour_path_clear(self->collision, self->feet, mid, to, 0.0f, R, STAND))
		return FALSE;
	start_move(self, LF_PARKOUR_STATE_HANG, mid, to, 0.5f, 0.0f, CORNER_S, FALSE,
	           LF_PARKOUR_STATE_HANG, &grip, NULL);
	return TRUE;
}

/* the shimmy: along the lip while the lead hand finds it, else round a corner */
static void
shimmy(
	LfPlayerMotor *self,
	gfloat         side,
	gfloat         delta
){
	LfLedge grip;
	LfLedge lead;
	gfloat t[3];
	gfloat at[3];
	gfloat ahead[3];
	gfloat dist;
	guint k;

	if (self->collision == NULL)
		return;
	hands_right(self->pk_hold.normal, t);
	for (k = 0; k < 3; k++)
		t[k] *= side;
	dist = lf_parkour_shimmy_speed(climb_skill(self)) * delta;

	/* a wall across the way first: the inside corner */
	if (shimmy_inside(self, t, dist))
		return;
	at[0] = self->pk_hold.face[0] + t[0] * dist;
	at[1] = self->pk_hold.lip_y;
	at[2] = self->pk_hold.face[2] + t[2] * dist;
	ahead[0] = at[0] + t[0] * HAND_SPAN;
	ahead[1] = at[1];
	ahead[2] = at[2] + t[2] * HAND_SPAN;
	if (lf_parkour_sense_grip(self->collision, ahead, self->pk_hold.normal, self->pk_hold.lip_y, R, STAND, &lead) &&
	    lf_parkour_sense_grip(self->collision, at, self->pk_hold.normal, self->pk_hold.lip_y, R, STAND, &grip) &&
	    grip.normal[0] * self->pk_hold.normal[0] + grip.normal[2] * self->pk_hold.normal[2] >= FACE_FOLLOW) {
		hang_at(self, &grip);
		return;
	}
	/* the lead hand found nothing: round the outside corner, or stop */
	(void)shimmy_outside(self, t);
}

static gboolean eave_top(LfPlayerMotor *self, gfloat x, gfloat z, gfloat low, gfloat high, gfloat *out_y,
                         gfloat *out_ny);

/* the roof under the hands at @at (x, z) near the held eave's height */
static gboolean
eave_roof_at(
	LfPlayerMotor *self,
	const gfloat  *at,
	gfloat        *out_y
){
	return eave_top(self, at[0], at[2], self->pk_hold.lip_y - EAVE_EDGE_RISE, self->pk_hold.lip_y + EAVE_EDGE_RISE,
	                out_y, NULL);
}

/*
 * shimmy_eave:
 * Gaps (G10): along an eave's edge.  The hands move along the wall's way;
 * at the new place the edge is found again on a line out from the wall
 * (roof inside, air outside, bisected), the lead hand a span on must find
 * roof too; a rake rises or falls with the edge.  The edge ending (a
 * gable, a corner) stops the shimmy.
 */
static void
shimmy_eave(
	LfPlayerMotor *self,
	gfloat         side,
	gfloat         delta
){
	LfLedge grip;
	gfloat t[3];
	gfloat at[3];
	gfloat probe[3];
	gfloat lo;
	gfloat hi;
	gfloat y;
	gfloat lip_y;
	gfloat dist;
	const gfloat *n;
	guint i;
	guint k;

	if (self->collision == NULL)
		return;
	n = self->pk_hold.normal;
	hands_right(n, t);
	for (k = 0; k < 3; k++)
		t[k] *= side;
	dist = lf_parkour_shimmy_speed(climb_skill(self)) * delta;
	at[0] = self->pk_hold.face[0] + t[0] * dist;
	at[1] = self->pk_hold.lip_y;
	at[2] = self->pk_hold.face[2] + t[2] * dist;
	/* roof inside the edge and the lead hand's roof a span on */
	for (k = 0; k < 3; k++)
		probe[k] = at[k] - n[k] * EAVE_EDGE_SPAN + t[k] * HAND_SPAN;
	if (!eave_roof_at(self, probe, &y))
		return;
	for (k = 0; k < 3; k++)
		probe[k] = at[k] - n[k] * EAVE_EDGE_SPAN;
	if (!eave_roof_at(self, probe, &lip_y))
		return;
	for (k = 0; k < 3; k++)
		probe[k] = at[k] + n[k] * EAVE_EDGE_SPAN;
	if (eave_roof_at(self, probe, &y))
		return;   /* no edge here: the roof runs on outward */
	lo = -EAVE_EDGE_SPAN;
	hi = EAVE_EDGE_SPAN;
	for (i = 0; i < EAVE_EDGE_BISECT; i++) {
		gfloat m = 0.5f * (lo + hi);

		for (k = 0; k < 3; k++)
			probe[k] = at[k] + n[k] * m;
		if (eave_roof_at(self, probe, &y)) {
			lo = m;
			lip_y = y;
		} else {
			hi = m;
		}
	}
	grip = self->pk_hold;
	grip.face[0] = at[0] + n[0] * lo;
	grip.face[1] = lip_y;
	grip.face[2] = at[2] + n[2] * lo;
	grip.lip_y = lip_y;
	grip.height = lip_y - self->feet[1];
	(void)hang_at(self, &grip);
}

static gboolean
hang_step(
	LfPlayerMotor      *self,
	const LfMotorInput *input,
	gfloat              delta,
	gboolean            fresh_jump
){
	/* the grip runs out on the Climbing skill and the body's Fatigue */
	self->pk_grip -= delta / lf_parkour_grip_seconds(climb_skill(self), fatigue_share(self));
	bill(self, HOLD_FATIGUE_S * delta);
	if (self->pk_grip <= 0.0f || fatigue_spent(self)) {
		self->pk_grip = MAX(0.0f, self->pk_grip);
		let_go(self);
		return FALSE;
	}
	if (input->crouch && !self->pk_crouch_spent) {
		let_go(self);
		return FALSE;
	}
	memset(self->move, 0, sizeof(self->move));
	if (fresh_jump) {
		self->pk_jump_spent = TRUE;
		if ((self->parkour_flags & LF_PARKOUR_LEAPS) != 0) {
			if (input->forward < -0.5f) {
				eject(self);
				return FALSE;
			}
			if (fabsf(input->right) > 0.1f && try_leap_side(self, input->right > 0.0f ? 1.0f : -1.0f))
				return TRUE;
		}
		if (try_climb_up(self))
			return TRUE;
		if ((self->parkour_flags & LF_PARKOUR_LEAPS) != 0 && try_leap_up(self))
			return TRUE;
		return TRUE;
	}
	if (input->forward > 0.5f && try_climb_up(self))
		return TRUE;
	if (input->forward < -0.5f && (self->parkour_flags & LF_PARKOUR_FREE_CLIMB) != 0 && !self->pk_hold.eave) {
		/* down off the lip onto the face below it */
		set_state(self, LF_PARKOUR_STATE_CLIMB);
		return TRUE;
	}
	/* the shimmy follows lips with a face under them; eaves with
	 * enhancements.parkour-eave-shimmy (gaps) */
	if (fabsf(input->right) > 0.1f && !self->pk_hold.eave)
		shimmy(self, input->right > 0.0f ? 1.0f : -1.0f, delta);
	else if (fabsf(input->right) > 0.1f && (self->parkour_flags & LF_PARKOUR_X_EAVE_SHIMMY) != 0)
		shimmy_eave(self, input->right > 0.0f ? 1.0f : -1.0f, delta);
	return TRUE;
}

/* ------------------------------------------------------------------ */
/* eaves (CLIMB-FIELD: a roof standing out over its wall)              */

#define EAVE_OUT    (0.8f)    /* parkour.js PARKOUR_EAVE_OUT: an eave stands out at most this */
#define EAVE_STEP   (0.05f)
#define EAVE_BISECT (5)

/* the roof's surface over (x, z) near the head: within [low, high] */
static gboolean
eave_top(
	LfPlayerMotor *self,
	gfloat         x,
	gfloat         z,
	gfloat         low,
	gfloat         high,
	gfloat        *out_y,
	gfloat        *out_ny
){
	LfCollisionHit hit;
	gfloat origin[3];
	gfloat down[3] = { 0.0f, -1.0f, 0.0f };

	origin[0] = x;
	origin[1] = high;
	origin[2] = z;
	if (!lf_collision_world_raycast_solid(self->collision, origin, down, high - low, &hit) ||
	    fabsf(hit.normal[1]) < 0.6427876f)
		return FALSE;
	*out_y = hit.position[1];
	if (out_ny != NULL)
		*out_ny = fabsf(hit.normal[1]);
	return TRUE;
}

/*
 * try_eave:
 * senseEaveLedge: the free climber's head is stopped under an overhang
 * while the wall goes on in front of it: down rays out from the wall
 * find the roof over the head and its outer edge (bisected); the body
 * swings out into a hang under that edge.
 */
static gboolean
try_eave(LfPlayerMotor *self)
{
	LfLedge eave;
	gfloat head;
	gfloat last;
	gfloat lip_y;
	gfloat lo;
	gfloat hi;
	gfloat out;
	gfloat hang[3];
	gfloat mid[3];
	const gfloat *n;
	const gfloat *f;
	guint i;

	if ((self->parkour_flags & LF_PARKOUR_HANG) == 0 || self->collision == NULL)
		return FALSE;
	n = self->pk_hold.normal;
	f = self->pk_hold.face;
	head = self->feet[1] + self->height;
	last = -1.0f;
	lip_y = 0.0f;
	for (out = EAVE_STEP; out <= EAVE_OUT + 1e-4f; out += EAVE_STEP) {
		gfloat y;

		if (!eave_top(self, f[0] + n[0] * out, f[2] + n[2] * out, head - 0.3f, head + 1.0f, &y, NULL))
			break;
		last = out;
		lip_y = y;
	}
	if (last < 0.0f || last >= EAVE_OUT - 1e-4f)
		return FALSE;
	lo = last;
	hi = last + EAVE_STEP;
	for (i = 0; i < EAVE_BISECT; i++) {
		gfloat y;
		gfloat m;

		m = 0.5f * (lo + hi);
		if (eave_top(self, f[0] + n[0] * m, f[2] + n[2] * m, head - 0.3f, head + 1.0f, &y, NULL)) {
			lo = m;
			lip_y = y;
		} else {
			hi = m;
		}
	}
	memset(&eave, 0, sizeof(eave));
	eave.result = LF_LEDGE_RESULT_LIP;
	eave.face[0] = f[0] + n[0] * lo;
	eave.face[1] = lip_y;
	eave.face[2] = f[2] + n[2] * lo;
	memcpy(eave.normal, n, sizeof(eave.normal));
	eave.lip_y = lip_y;
	eave.height = lip_y - self->feet[1];
	eave.eave = TRUE;
	lf_parkour_hang_feet(&eave, R, hang);
	eave.hang_fits = fits(self, hang, STAND);
	if (!eave.hang_fits)
		return FALSE;
	/* out from the wall at this height, then up into the hang */
	mid[0] = hang[0];
	mid[1] = MIN(self->feet[1], hang[1]) - 0.1f;   /* a hair down first, off the eave's underside */
	mid[2] = hang[2];
	if (!lf_parkour_path_clear(self->collision, self->feet, mid, hang, 0.0f, R, STAND))
		return FALSE;
	start_move(self, LF_PARKOUR_STATE_HANG, mid, hang, 0.4f, 0.0f, CATCH_S * 3.0f, FALSE,
	           LF_PARKOUR_STATE_HANG, &eave, NULL);
	tally(self, LF_SKILL_CLIMBING);
	return TRUE;
}

/* from an eave's hang: straight up and onto the roof behind its edge */
static gboolean
try_eave_mantle(LfPlayerMotor *self)
{
	const LfLedge *eave;
	gfloat into[3];
	gfloat up[3];
	gfloat land[3];
	gfloat y;
	gfloat ny;
	gfloat body;
	guint pass;

	eave = &self->pk_hold;
	if (!eave->eave || (self->parkour_flags & LF_PARKOUR_MANTLE) == 0 || self->collision == NULL)
		return FALSE;
	into[0] = -eave->normal[0];
	into[1] = 0.0f;
	into[2] = -eave->normal[2];
	land[0] = eave->face[0] + into[0] * (R + 0.12f);
	land[2] = eave->face[2] + into[2] * (R + 0.12f);
	if (!eave_top(self, land[0], land[2], eave->lip_y - 0.2f, eave->lip_y + 1.2f, &y, &ny))
		return FALSE;
	land[1] = y + (R / MAX(ny, 0.1f) - R);
	up[0] = self->feet[0];
	up[1] = eave->lip_y + UP_GAP;
	up[2] = self->feet[2];
	for (pass = 0; pass < 2; pass++) {
		body = pass == 0 ? STAND : CROUCH;
		if (!lf_parkour_capsule_fits(self->collision, land, R, body) ||
		    !lf_parkour_path_clear(self->collision, self->feet, up, land, 0.03f, R, body))
			continue;
		start_move(self, LF_PARKOUR_STATE_MANTLE, up, land, 0.7f, 0.03f,
		           lf_parkour_mantle_duration(LF_PARKOUR_HANG_DROP, climb_skill(self)), pass == 1,
		           LF_PARKOUR_STATE_NONE, NULL, NULL);
		tally(self, LF_SKILL_CLIMBING);
		bill(self, MOVE_FATIGUE);
		return TRUE;
	}
	return FALSE;
}

/* ------------------------------------------------------------------ */
/* the free climb                                                      */

/* a level ray from the axis at this share of the body meets the wall */
static gboolean
wall_contact(
	LfPlayerMotor *self,
	gfloat         share,
	gfloat        *normal,
	gfloat        *point
){
	LfCollisionHit hit;
	gfloat origin[3];
	gfloat into[3];
	gfloat len;

	into[0] = -self->pk_hold.normal[0];
	into[1] = 0.0f;
	into[2] = -self->pk_hold.normal[2];
	origin[0] = self->feet[0];
	origin[1] = self->feet[1] + self->height * share;
	origin[2] = self->feet[2];
	if (!lf_collision_world_raycast_solid(self->collision, origin, into, R + CONTACT + 0.05f, &hit) ||
	    fabsf(hit.normal[1]) > 0.5f)
		return FALSE;
	len = sqrtf(hit.normal[0] * hit.normal[0] + hit.normal[2] * hit.normal[2]);
	if (len < 1e-4f)
		return FALSE;
	if (normal != NULL) {
		normal[0] = hit.normal[0] / len;
		normal[1] = 0.0f;
		normal[2] = hit.normal[2] / len;
		if (normal[0] * into[0] + normal[2] * into[2] > 0.0f) {
			normal[0] = -normal[0];
			normal[2] = -normal[2];
		}
	}
	if (point != NULL)
		memcpy(point, hit.position, sizeof(hit.position));
	return TRUE;
}

/*
 * crack_near:
 * Gaps (G10, Parkour-Arc's crack scan): level rays into the wall at the
 * hands' height, 0.2 and 0.35 to either side of the body, look for a
 * hold better than the flat face: a seam or a recess CRACK_DEPTH deeper
 * than the face before the body, or an inside corner (a face turned more
 * than 30 degrees from the one climbed).
 */
static gboolean
crack_near(LfPlayerMotor *self)
{
	static const gfloat offsets[4] = { -CRACK_REACH, -0.2f, 0.2f, CRACK_REACH };
	LfCollisionHit hit;
	gfloat origin[3];
	gfloat into[3];
	gfloat t[3];
	gfloat centre;
	guint i;

	into[0] = -self->pk_hold.normal[0];
	into[1] = 0.0f;
	into[2] = -self->pk_hold.normal[2];
	hands_right(self->pk_hold.normal, t);
	origin[0] = self->feet[0];
	origin[1] = self->feet[1] + self->height * 0.85f;
	origin[2] = self->feet[2];
	if (!lf_collision_world_raycast_solid(self->collision, origin, into, R + CONTACT + 0.4f, &hit))
		return FALSE;
	centre = hit.distance;
	for (i = 0; i < G_N_ELEMENTS(offsets); i++) {
		gfloat side[3];
		gfloat len;

		side[0] = origin[0] + t[0] * offsets[i];
		side[1] = origin[1];
		side[2] = origin[2] + t[2] * offsets[i];
		/* the hand's way out to the side must be free */
		if (lf_collision_world_raycast_solid(self->collision, origin, t, fabsf(offsets[i]), NULL) &&
		    offsets[i] > 0.0f)
			continue;
		if (!lf_collision_world_raycast_solid(self->collision, side, into, R + CONTACT + 0.4f, &hit))
			continue;
		len = sqrtf(hit.normal[0] * hit.normal[0] + hit.normal[2] * hit.normal[2]);
		if (len > 1e-4f && fabsf(hit.normal[1]) < 0.5f &&
		    fabsf(hit.normal[0] * self->pk_hold.normal[0] + hit.normal[2] * self->pk_hold.normal[2]) / len <
		    FACE_FOLLOW)
			return TRUE;   /* an inside corner */
		if (hit.distance - centre >= CRACK_DEPTH && hit.distance - centre <= 0.4f)
			return TRUE;   /* a seam or a recess */
	}
	return FALSE;
}

gboolean
lf_player_motor_get_parkour_crack(LfPlayerMotor *self)
{
	g_return_val_if_fail(LF_IS_PLAYER_MOTOR(self), FALSE);

	return self->parkour == LF_PARKOUR_STATE_CLIMB && self->pk_crack;
}

static gboolean
climb_step(
	LfPlayerMotor      *self,
	const LfMotorInput *input,
	gfloat              delta,
	gboolean            fresh_jump
){
	LfCollisionMove mv;
	gfloat motion[3];
	gfloat t[3];
	gfloat n[3];
	gfloat point[3];
	gfloat speed;
	gfloat old_y;
	gboolean still;
	gboolean top;
	guint k;

	if (self->collision == NULL) {
		let_go(self);
		return FALSE;
	}
	still = input->forward == 0.0f && input->right == 0.0f;
	/* gaps (G10): a hand in a crack rests the grip (wedged and still: not spent at all) */
	self->pk_crack = (self->parkour_flags & LF_PARKOUR_X_CRACKS) != 0 && crack_near(self);
	self->pk_grip -= (self->pk_crack ? (still ? 0.0f : GRIP_REST) : (still ? GRIP_REST : 1.0f)) * delta /
	                 lf_parkour_grip_seconds(climb_skill(self), fatigue_share(self));
	bill(self, (still ? 0.5f : 1.0f) * HOLD_FATIGUE_S * delta);
	if (self->pk_grip <= 0.0f || fatigue_spent(self) || (input->crouch && !self->pk_crouch_spent)) {
		self->pk_grip = MAX(0.0f, self->pk_grip);
		let_go(self);
		return FALSE;
	}
	if (fresh_jump) {
		self->pk_jump_spent = TRUE;
		if ((self->parkour_flags & LF_PARKOUR_LEAPS) != 0)
			eject(self);
		else
			let_go(self);
		return FALSE;
	}

	/* the classic climb's pace (doubled under the effect) times the skill's share */
	speed = lf_motor_climbing_speed(self) * lerpf(CLIMB_MIN, CLIMB_MAX, (gfloat)climb_skill(self) / 100.0f);
	if (self->pk_crack)
		speed *= CRACK_SPEED;
	hands_right(self->pk_hold.normal, t);
	old_y = self->feet[1];
	for (k = 0; k < 3; k++)
		motion[k] = t[k] * input->right * speed * delta;
	motion[1] = input->forward * speed * delta;
	memset(self->move, 0, sizeof(self->move));
	lf_motor_move(self, motion, 0.0f, FALSE, &mv);
	memcpy(self->feet, mv.position, sizeof(self->feet));

	/* keep to the wall: the head's ray follows a face that turns */
	top = wall_contact(self, 0.8f, n, point);
	if (top) {
		gfloat gap;
		gfloat held[3];

		memcpy(self->pk_hold.normal, n, sizeof(n));
		memcpy(self->pk_hold.face, point, sizeof(point));
		/*
		 * keep the body a hair off the face rather than pressed to it:
		 * a capsule touching the wall's triangle edges inside the
		 * mover's skin cannot slide up past them
		 */
		gap = (self->feet[0] - point[0]) * n[0] + (self->feet[2] - point[2]) * n[2];
		held[0] = self->feet[0] + n[0] * (R + UP_GAP - gap);
		held[1] = self->feet[1];
		held[2] = self->feet[2] + n[2] * (R + UP_GAP - gap);
		if (fabsf(R + UP_GAP - gap) > 1e-3f && fits(self, held, self->height))
			memcpy(self->feet, held, sizeof(held));
	} else if (!wall_contact(self, 0.4f, NULL, NULL) && !wall_contact(self, 0.2f, NULL, NULL)) {
		let_go(self);
		return FALSE;
	}

	/* the head stopped under an overhang with the wall still before it: an eave */
	if (top && input->forward > 0.0f && motion[1] > 0.0f && self->feet[1] - old_y < 0.25f * motion[1] &&
	    try_eave(self))
		return TRUE;

	/* the top: the wall gone at the head with a lip in reach is held */
	if (!top && input->forward > 0.0f) {
		LfLedge ledge;
		gfloat into[3];

		into[0] = -self->pk_hold.normal[0];
		into[1] = 0.0f;
		into[2] = -self->pk_hold.normal[2];
		if (lf_parkour_sense_ledge(self->collision, self->feet, into, R, STAND, self->height * 0.3f,
		                           lf_parkour_reach(climb_skill(self), self->abilities.overencumbered) +
		                           LF_PARKOUR_AIR_REACH, &ledge)) {
			if ((self->parkour_flags & LF_PARKOUR_MANTLE) != 0 && ledge.can_stand &&
			    ((self->parkour_flags & LF_PARKOUR_HANG) == 0 || ledge.height < LF_PARKOUR_HANG_LOW)) {
				start_mantle(self, &ledge);
				return TRUE;
			}
			if (ledge.height >= LF_PARKOUR_HANG_LOW - 0.6f && try_hang(self, &ledge, CATCH_S))
				return TRUE;
			if ((self->parkour_flags & LF_PARKOUR_MANTLE) != 0 && ledge.can_stand) {
				start_mantle(self, &ledge);
				return TRUE;
			}
		}
		/* no way on up: the climber stays */
		self->feet[1] = MIN(self->feet[1], old_y);
	}

	/* down to the ground: stand */
	if (input->forward < 0.0f) {
		gfloat ground;

		if (lf_collision_world_probe_ground(self->collision, self->feet, CLIMB_GROUND, &ground)) {
			self->feet[1] = ground;
			self->grounded = TRUE;
			self->grounded_time = 0.0f;
			self->falling = FALSE;
			set_state(self, LF_PARKOUR_STATE_NONE);
			return TRUE;
		}
	}
	return TRUE;
}

void
lf_player_motor_set_parkour_gate(
	LfPlayerMotor *self,
	gint           gate
){
	g_return_if_fail(LF_IS_PLAYER_MOTOR(self));

	self->pk_climb_gate = CLAMP(gate, 0, 100);
}

gboolean
lf_player_motor_take_gate_refusal(LfPlayerMotor *self)
{
	gboolean refused;

	g_return_val_if_fail(LF_IS_PLAYER_MOTOR(self), FALSE);

	refused = self->pk_gate_refused;
	self->pk_gate_refused = FALSE;
	return refused;
}

/* Forward held against a wall: the free climb starts on the classic's roll */
static gboolean
try_free_climb(
	LfPlayerMotor      *self,
	const LfMotorInput *input,
	gfloat              delta
){
	LfCollisionHit hit;
	gfloat origin[3];
	gfloat dir[3];
	gfloat n[3];
	gfloat len;
	gfloat need;

	if ((self->parkour_flags & LF_PARKOUR_FREE_CLIMB) == 0 || self->collision == NULL ||
	    input->forward <= 0.0f || self->pk_grip < GRIP_MIN) {
		self->pk_wall_timer = 0.0f;
		return FALSE;
	}
	look_dir(input->yaw, dir);
	origin[0] = self->feet[0];
	origin[1] = self->feet[1] + self->height * 0.5f;
	origin[2] = self->feet[2];
	if (!lf_collision_world_raycast_solid(self->collision, origin, dir, R + CONTACT, &hit) ||
	    fabsf(hit.normal[1]) > 0.5f) {
		self->pk_wall_timer = 0.0f;
		return FALSE;
	}
	len = sqrtf(hit.normal[0] * hit.normal[0] + hit.normal[2] * hit.normal[2]);
	n[0] = hit.normal[0] / len;
	n[1] = 0.0f;
	n[2] = hit.normal[2] / len;
	if (n[0] * dir[0] + n[2] * dir[2] > 0.0f) {
		n[0] = -n[0];
		n[2] = -n[2];
	}
	if (-(n[0] * dir[0] + n[2] * dir[2]) < FACING_DOT) {
		self->pk_wall_timer = 0.0f;
		return FALSE;
	}
	self->pk_wall_timer += delta;
	need = lerpf(START_MIN_S, START_MAX_S, (gfloat)climb_skill(self) / 100.0f);
	if (self->pk_wall_timer < need)
		return FALSE;
	self->pk_wall_timer = 0.0f;
	/* gaps (G10): the climbing gate: too little Climbing and the wall stays a wall */
	if (self->pk_climb_gate > 0 && climb_skill(self) < self->pk_climb_gate) {
		self->pk_gate_refused = TRUE;
		return FALSE;
	}
	/* Daggerfall's climbing check (ClimbingMotor's start chance; it tallies Climbing) */
	if (!lf_motor_climbing_skill_check(self, START_CLIMB_CHANCE))
		return FALSE;
	memset(&self->pk_hold, 0, sizeof(self->pk_hold));
	memcpy(self->pk_hold.normal, n, sizeof(n));
	memcpy(self->pk_hold.face, hit.position, sizeof(hit.position));
	self->pk_hold.lip_y = hit.position[1];
	lf_motor_cancel_movement(self);
	self->grounded = FALSE;
	self->grounded_time = 0.0f;
	self->crouched = FALSE;
	self->height = STAND;
	set_state(self, LF_PARKOUR_STATE_CLIMB);
	return TRUE;
}

/* crouched off an edge: lowered into a hang under it (CLIMB-DOWN) */
static gboolean
try_lower_dir(
	LfPlayerMotor *self,
	const gfloat  *dir
){
	LfLedge grip;
	gfloat to[3];
	gfloat up[3];

	if ((self->parkour_flags & LF_PARKOUR_CLIMB_DOWN) == 0 || (self->parkour_flags & LF_PARKOUR_HANG) == 0 ||
	    self->collision == NULL || self->pk_grip < GRIP_MIN)
		return FALSE;
	if (!lf_parkour_sense_edge(self->collision, self->feet, dir, R, STAND, &grip))
		return FALSE;
	lf_parkour_hang_feet(&grip, R, to);
	up[0] = to[0];
	up[1] = MAX(self->feet[1], grip.lip_y) + UP_GAP;
	up[2] = to[2];
	start_move(self, LF_PARKOUR_STATE_LOWER, up, to, LOWER_SPLIT, 0.0f,
	           lerpf(LOWER_MIN_S, LOWER_MAX_S, (gfloat)climb_skill(self) / 100.0f), FALSE,
	           LF_PARKOUR_STATE_HANG, &grip, NULL);
	self->pk_crouch_spent = TRUE;
	tally(self, LF_SKILL_CLIMBING);
	return TRUE;
}

static gboolean
try_lower(
	LfPlayerMotor      *self,
	const LfMotorInput *input
){
	gfloat forward[3];
	gfloat right[3];
	gfloat dir[3];

	if (input->forward == 0.0f && input->right == 0.0f)
		return FALSE;
	lf_motor_heading_vectors(input->yaw, forward, right);
	dir[0] = forward[0] * input->forward + right[0] * input->right;
	dir[1] = 0.0f;
	dir[2] = forward[2] * input->forward + right[2] * input->right;
	return try_lower_dir(self, dir);
}

/* ------------------------------------------------------------------ */
/* the wall run (gaps, G10)                                            */

/*
 * try_wall_run:
 * A running jump beside a wall (Jump held, Forward held, in the first
 * half second off the ground, at least WALLRUN_MIN_SPEED along the wall):
 * level rays to either side at the waist and the head find a wall within
 * WALLRUN_SIDE whose face runs within 35 degrees of the body's way.  The
 * body takes the wall: its way along it, its speed, a small lift.
 */
static gboolean
try_wall_run(
	LfPlayerMotor      *self,
	const LfMotorInput *input
){
	LfCollisionHit hit;
	gfloat origin[3];
	gfloat side[3];
	gfloat way[3];
	gfloat n[3];
	gfloat speed;
	gfloat along;
	gfloat len;
	gint s;

	if ((self->parkour_flags & LF_PARKOUR_X_WALL_RUN) == 0 || self->collision == NULL || self->grounded ||
	    !self->pk_was_running || self->pk_off_ground > 0.5f || !input->jump_held || input->forward <= 0.5f ||
	    self->pk_quiet > 0.0f || self->pk_grip < GRIP_MIN || fatigue_spent(self))
		return FALSE;
	speed = sqrtf(self->velocity[0] * self->velocity[0] + self->velocity[2] * self->velocity[2]);
	if (speed < WALLRUN_MIN_SPEED)
		return FALSE;
	way[0] = self->velocity[0] / speed;
	way[1] = 0.0f;
	way[2] = self->velocity[2] / speed;
	for (s = -1; s <= 1; s += 2) {
		/* the body's left (-1) or right (+1) */
		side[0] = -way[2] * (gfloat)s;
		side[1] = 0.0f;
		side[2] = way[0] * (gfloat)s;
		origin[0] = self->feet[0];
		origin[1] = self->feet[1] + self->height * 0.5f;
		origin[2] = self->feet[2];
		if (!lf_collision_world_raycast_solid(self->collision, origin, side, R + WALLRUN_SIDE, &hit) ||
		    fabsf(hit.normal[1]) > 0.3f)
			continue;
		len = sqrtf(hit.normal[0] * hit.normal[0] + hit.normal[2] * hit.normal[2]);
		if (len < 1e-4f)
			continue;
		n[0] = hit.normal[0] / len;
		n[1] = 0.0f;
		n[2] = hit.normal[2] / len;
		if (n[0] * side[0] + n[2] * side[2] > 0.0f) {
			n[0] = -n[0];
			n[2] = -n[2];
		}
		/* the way runs along the face, not into it */
		if (fabsf(n[0] * way[0] + n[2] * way[2]) > WALLRUN_ALONG)
			continue;
		/* a wall, not a rail: it is there at the head too */
		origin[1] = self->feet[1] + self->height * 0.9f;
		if (!lf_collision_world_raycast_solid(self->collision, origin, side, R + WALLRUN_SIDE + 0.1f, NULL))
			continue;
		/* the way along the face, the speed it keeps */
		along = way[0] * n[0] + way[2] * n[2];
		self->pk_wr_dir[0] = way[0] - n[0] * along;
		self->pk_wr_dir[1] = 0.0f;
		self->pk_wr_dir[2] = way[2] - n[2] * along;
		len = sqrtf(self->pk_wr_dir[0] * self->pk_wr_dir[0] + self->pk_wr_dir[2] * self->pk_wr_dir[2]);
		if (len < 1e-4f)
			continue;
		self->pk_wr_dir[0] /= len;
		self->pk_wr_dir[2] /= len;
		self->pk_wr_speed = speed * len;
		if (self->pk_wr_speed < WALLRUN_MIN_SPEED)
			continue;
		self->pk_wr_vy = MAX(self->velocity[1], 0.0f) * 0.5f + WALLRUN_LIFT;
		self->pk_wr_time = 0.0f;
		self->pk_wr_max = lerpf(WALLRUN_MIN_S, WALLRUN_MAX_S, (gfloat)jump_skill(self) / 100.0f);
		memset(&self->pk_hold, 0, sizeof(self->pk_hold));
		memcpy(self->pk_hold.normal, n, sizeof(n));
		memcpy(self->pk_hold.face, hit.position, sizeof(hit.position));
		self->pk_hold.lip_y = hit.position[1];
		lf_motor_cancel_movement(self);
		self->grounded = FALSE;
		self->grounded_time = 0.0f;
		self->jumping = FALSE;
		self->falling = FALSE;
		set_state(self, LF_PARKOUR_STATE_WALL_RUN);
		tally(self, LF_SKILL_JUMPING);
		bill(self, MOVE_FATIGUE);
		return TRUE;
	}
	return FALSE;
}

/* the wall run ends: the body flies on with the run's velocity (@kick: off the wall) */
static void
wall_run_off(
	LfPlayerMotor *self,
	gboolean       kick
){
	const gfloat *n;

	n = self->pk_hold.normal;
	let_go(self);
	if (kick) {
		self->move[0] = self->pk_wr_dir[0] * self->pk_wr_speed * 0.7f + n[0] * WALLRUN_KICK_OUT;
		self->move[1] = WALLRUN_KICK_UP;
		self->move[2] = self->pk_wr_dir[2] * self->pk_wr_speed * 0.7f + n[2] * WALLRUN_KICK_OUT;
		self->jumping = TRUE;
		self->falling = FALSE;
		self->pk_quiet = EJECT_QUIET_S;
		tally(self, LF_SKILL_JUMPING);
		bill(self, MOVE_FATIGUE);
	} else {
		self->move[0] = self->pk_wr_dir[0] * self->pk_wr_speed;
		self->move[1] = MIN(self->pk_wr_vy, 0.0f);
		self->move[2] = self->pk_wr_dir[2] * self->pk_wr_speed;
		self->pk_quiet = QUIET_S;
	}
	set_state(self, LF_PARKOUR_STATE_FLIGHT);
}

/*
 * wall_run_step:
 * Along the wall at the run's speed, the rise falling under
 * WALLRUN_GRAVITY of gravity, a hair off the face.  It ends after its
 * time, when Forward is let go, the wall ends or something stands in the
 * way (a fall with the run's velocity), on the ground, or with Jump (a
 * kick off the wall, up and out).
 */
static gboolean
wall_run_step(
	LfPlayerMotor      *self,
	const LfMotorInput *input,
	gfloat              delta,
	gboolean            fresh_jump
){
	LfCollisionMove mv;
	LfCollisionHit hit;
	gfloat motion[3];
	gfloat origin[3];
	gfloat into[3];
	gfloat start[3];
	gfloat planned;
	gfloat moved;
	gfloat ground;
	gfloat len;

	if (self->collision == NULL) {
		let_go(self);
		return FALSE;
	}
	if (fresh_jump) {
		self->pk_jump_spent = TRUE;
		wall_run_off(self, TRUE);
		return FALSE;
	}
	self->pk_wr_time += delta;
	if (self->pk_wr_time >= self->pk_wr_max || input->forward <= 0.0f || (input->crouch && !self->pk_crouch_spent) ||
	    fatigue_spent(self)) {
		wall_run_off(self, FALSE);
		return FALSE;
	}
	self->pk_wr_vy -= 9.81f * WALLRUN_GRAVITY * delta;
	motion[0] = self->pk_wr_dir[0] * self->pk_wr_speed * delta;
	motion[1] = self->pk_wr_vy * delta;
	motion[2] = self->pk_wr_dir[2] * self->pk_wr_speed * delta;
	memset(self->move, 0, sizeof(self->move));
	memcpy(start, self->feet, sizeof(start));
	/* lf_motor_move() moves the feet itself */
	lf_motor_move(self, motion, 0.0f, FALSE, &mv);
	planned = sqrtf(motion[0] * motion[0] + motion[2] * motion[2]);
	moved = sqrtf((self->feet[0] - start[0]) * (self->feet[0] - start[0]) +
	              (self->feet[2] - start[2]) * (self->feet[2] - start[2]));
	/* something in the way along the wall */
	if (moved < 0.5f * planned) {
		wall_run_off(self, FALSE);
		return FALSE;
	}
	/* the feet found the ground */
	if (self->pk_wr_vy < 0.0f && lf_collision_world_probe_ground(self->collision, self->feet, CLIMB_GROUND, &ground)) {
		self->feet[1] = ground;
		let_go(self);
		self->falling = FALSE;
		self->grounded = TRUE;
		self->grounded_time = 0.0f;
		return FALSE;
	}
	/* keep to the wall: it ends, and the run with it */
	into[0] = -self->pk_hold.normal[0];
	into[1] = 0.0f;
	into[2] = -self->pk_hold.normal[2];
	origin[0] = self->feet[0];
	origin[1] = self->feet[1] + self->height * 0.5f;
	origin[2] = self->feet[2];
	if (!lf_collision_world_raycast_solid(self->collision, origin, into, R + WALLRUN_SIDE + 0.1f, &hit) ||
	    fabsf(hit.normal[1]) > 0.3f) {
		wall_run_off(self, FALSE);
		return FALSE;
	}
	len = sqrtf(hit.normal[0] * hit.normal[0] + hit.normal[2] * hit.normal[2]);
	if (len > 1e-4f) {
		gfloat n[3];
		gfloat gap;
		gfloat held[3];
		gfloat along;

		n[0] = hit.normal[0] / len;
		n[1] = 0.0f;
		n[2] = hit.normal[2] / len;
		if (n[0] * into[0] + n[2] * into[2] > 0.0f) {
			n[0] = -n[0];
			n[2] = -n[2];
		}
		/* a face that turns more than 30 degrees ends the run */
		if (n[0] * self->pk_hold.normal[0] + n[2] * self->pk_hold.normal[2] < FACE_FOLLOW) {
			wall_run_off(self, FALSE);
			return FALSE;
		}
		memcpy(self->pk_hold.normal, n, sizeof(n));
		memcpy(self->pk_hold.face, hit.position, sizeof(hit.position));
		/* the way follows the face's gentle turns */
		along = self->pk_wr_dir[0] * n[0] + self->pk_wr_dir[2] * n[2];
		self->pk_wr_dir[0] -= n[0] * along;
		self->pk_wr_dir[2] -= n[2] * along;
		len = sqrtf(self->pk_wr_dir[0] * self->pk_wr_dir[0] + self->pk_wr_dir[2] * self->pk_wr_dir[2]);
		if (len > 1e-4f) {
			self->pk_wr_dir[0] /= len;
			self->pk_wr_dir[2] /= len;
		}
		/* a hair off the face */
		gap = (self->feet[0] - hit.position[0]) * n[0] + (self->feet[2] - hit.position[2]) * n[2];
		held[0] = self->feet[0] + n[0] * (R + UP_GAP - gap);
		held[1] = self->feet[1];
		held[2] = self->feet[2] + n[2] * (R + UP_GAP - gap);
		if (fabsf(R + UP_GAP - gap) > 1e-3f && fits(self, held, self->height))
			memcpy(self->feet, held, sizeof(held));
	}
	return TRUE;
}

/* ------------------------------------------------------------------ */
/* the step                                                            */

gboolean
lf_motor_parkour_holds(LfPlayerMotor *self)
{
	return self->pk_moving || self->parkour == LF_PARKOUR_STATE_HANG ||
	       self->parkour == LF_PARKOUR_STATE_CLIMB || self->parkour == LF_PARKOUR_STATE_WALL_RUN;
}

void
lf_motor_parkour_reset(LfPlayerMotor *self)
{
	self->pk_moving = FALSE;
	self->pk_chain = FALSE;
	self->pk_wall_timer = 0.0f;
	self->pk_quiet = 0.0f;
	self->pk_request = FALSE;
	memset(&self->pk_hold, 0, sizeof(self->pk_hold));
	set_state(self, LF_PARKOUR_STATE_NONE);
}

gboolean
lf_motor_parkour_step(
	LfPlayerMotor      *self,
	const LfMotorInput *input,
	gfloat              delta
){
	gboolean fresh_jump;
	gboolean request;

	self->pk_yaw = input->yaw;
	if (self->parkour_flags == LF_PARKOUR_NONE || self->ride_base > 0.0f || self->swimming) {
		if (self->parkour != LF_PARKOUR_STATE_NONE) {
			gboolean held;

			held = lf_motor_parkour_holds(self);
			lf_motor_parkour_reset(self);
			if (held)
				let_go(self);
		}
		self->pk_request = FALSE;
		return FALSE;
	}

	/* a press is spent until let go; so is the crouch that started a lower */
	if (!input->jump && !input->jump_held)
		self->pk_jump_spent = FALSE;
	if (!input->crouch)
		self->pk_crouch_spent = FALSE;
	fresh_jump = input->jump && !self->pk_jump_spent;
	request = self->pk_request;
	self->pk_request = FALSE;
	if (self->pk_quiet > 0.0f)
		self->pk_quiet -= delta;

	/* the feet on the ground: the grip comes back, the coyote clock starts */
	if (self->grounded && !lf_motor_parkour_holds(self)) {
		self->pk_grip = MIN(1.0f, self->pk_grip + delta / GRIP_REGEN_S);
		self->pk_off_ground = 0.0f;
		self->pk_was_running = self->running && input->forward > 0.5f;
	} else {
		self->pk_off_ground += delta;
	}

	if (self->pk_moving) {
		step_move(self, delta);
		return TRUE;
	}
	switch (self->parkour) {
	case LF_PARKOUR_STATE_HANG:
		return hang_step(self, input, delta, fresh_jump);
	case LF_PARKOUR_STATE_CLIMB:
		return climb_step(self, input, delta, fresh_jump);
	case LF_PARKOUR_STATE_WALL_RUN:
		/* gaps (G10) */
		return wall_run_step(self, input, delta, fresh_jump);
	case LF_PARKOUR_STATE_FLIGHT:
		if (self->grounded) {
			set_state(self, LF_PARKOUR_STATE_NONE);
			break;
		}
		if (self->pk_quiet <= 0.0f && try_catch(self, input))
			return TRUE;
		return FALSE;
	case LF_PARKOUR_STATE_NONE:
	case LF_PARKOUR_STATE_MANTLE:
	case LF_PARKOUR_STATE_CLAMBER:
	case LF_PARKOUR_STATE_VAULT:
	case LF_PARKOUR_STATE_LOWER:
	case LF_PARKOUR_STATE_LEAP:
	default:
		set_state(self, LF_PARKOUR_STATE_NONE);
		break;
	}

	if (self->grounded) {
		gboolean may_jump;

		may_jump = self->grounded_time >= JUMP_MIN_GROUNDED || self->was_climbing;
		if (((fresh_jump && may_jump) || request) && try_ground_moves(self, input)) {
			self->pk_jump_spent = fresh_jump;
			return TRUE;
		}
		if (fresh_jump && may_jump && try_run_leap(self, input, FALSE)) {
			self->pk_jump_spent = TRUE;
			return FALSE;
		}
		if (input->crouch && !self->pk_crouch_spent && try_lower(self, input))
			return TRUE;
		if (try_free_climb(self, input, delta))
			return TRUE;
		return FALSE;
	}

	/* in the air: the late running leap, then the catch */
	if (fresh_jump && !self->jumping && self->pk_was_running && self->pk_off_ground <= COYOTE_S &&
	    try_run_leap(self, input, TRUE)) {
		self->pk_jump_spent = TRUE;
		return FALSE;
	}
	if ((input->jump_held || request) && self->pk_quiet <= 0.0f && try_catch(self, input))
		return TRUE;
	/* gaps (G10): a running jump beside a wall runs on along it */
	if (try_wall_run(self, input))
		return TRUE;
	/* gaps (G10): a wall grasped in the air starts the free climb too (Forward and Jump held) */
	if ((self->parkour_flags & LF_PARKOUR_X_AIR_CLIMB) != 0 && input->jump_held && input->forward > 0.0f &&
	    self->pk_quiet <= 0.0f && try_free_climb(self, input, delta))
		return TRUE;
	return FALSE;
}

/* ------------------------------------------------------------------ */
/* saving                                                              */

static GVariant *
vec3(const gfloat *v)
{
	return g_variant_new("(ddd)", (gdouble)v[0], (gdouble)v[1], (gdouble)v[2]);
}

/*
 * lf_motor_parkour_save:
 * A hang or a free climb is saved as it is; a move in flight is saved
 * as where it ends (a mantle standing on its top, a leap or a lower in
 * the hang it ends in, a vault standing past its obstacle), so @feet is
 * moved to that end.
 */
GVariant *
lf_motor_parkour_save(
	LfPlayerMotor *self,
	gfloat        *feet
){
	GVariantBuilder builder;
	LfParkourState state;
	const LfLedge *hold;

	state = self->parkour;
	hold = &self->pk_hold;
	if (self->pk_moving) {
		/* a chained move (over a parapet into a hang) ends at its second leg's end */
		memcpy(feet, self->pk_chain ? self->pk_chain_to : self->pk_to, sizeof(self->pk_to));
		state = self->pk_then == LF_PARKOUR_STATE_HANG || self->pk_then == LF_PARKOUR_STATE_CLIMB
		        ? self->pk_then : LF_PARKOUR_STATE_NONE;
		if (state != LF_PARKOUR_STATE_NONE)
			hold = &self->pk_next;
	}
	if (state != LF_PARKOUR_STATE_HANG && state != LF_PARKOUR_STATE_CLIMB)
		state = LF_PARKOUR_STATE_NONE;

	g_variant_builder_init(&builder, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add(&builder, "{sv}", "state",
	                      g_variant_new_string(lf_enum_to_nick(LF_TYPE_PARKOUR_STATE, (gint)state)));
	g_variant_builder_add(&builder, "{sv}", "grip", g_variant_new_double((gdouble)CLAMP(self->pk_grip, 0.0f, 1.0f)));
	g_variant_builder_add(&builder, "{sv}", "face", vec3(hold->face));
	g_variant_builder_add(&builder, "{sv}", "normal", vec3(hold->normal));
	g_variant_builder_add(&builder, "{sv}", "lip-y", g_variant_new_double((gdouble)hold->lip_y));
	g_variant_builder_add(&builder, "{sv}", "depth", g_variant_new_double((gdouble)hold->depth));
	g_variant_builder_add(&builder, "{sv}", "eave", g_variant_new_boolean(state != LF_PARKOUR_STATE_NONE && hold->eave));
	return g_variant_builder_end(&builder);
}

static gboolean
read_vec3(
	GVariant    *state,
	const gchar *key,
	gfloat      *out
){
	gdouble x;
	gdouble y;
	gdouble z;

	if (!g_variant_lookup(state, key, "(ddd)", &x, &y, &z) || !isfinite(x) || !isfinite(y) || !isfinite(z))
		return FALSE;
	if (out != NULL) {
		out[0] = (gfloat)x;
		out[1] = (gfloat)y;
		out[2] = (gfloat)z;
	}
	return TRUE;
}

gboolean
lf_motor_parkour_check(
	GVariant  *state,
	GError   **error
){
	const gchar *nick;
	gint value;
	gdouble grip;
	gdouble lip;
	gdouble depth;
	gfloat normal[3];

	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT) ||
	    !g_variant_lookup(state, "state", "&s", &nick) ||
	    !lf_enum_from_nick(LF_TYPE_PARKOUR_STATE, nick, &value) ||
	    (value != LF_PARKOUR_STATE_NONE && value != LF_PARKOUR_STATE_HANG && value != LF_PARKOUR_STATE_CLIMB)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "motor state: bad 'parkour' state");
		return FALSE;
	}
	if (!g_variant_lookup(state, "grip", "d", &grip) || !isfinite(grip) || grip < 0.0 || grip > 1.0 ||
	    !g_variant_lookup(state, "lip-y", "d", &lip) || !isfinite(lip) ||
	    !g_variant_lookup(state, "depth", "d", &depth) || !isfinite(depth) || depth < 0.0 || depth > 1.01 ||
	    !read_vec3(state, "face", NULL) || !read_vec3(state, "normal", normal) ||
	    !g_variant_lookup(state, "eave", "b", NULL)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "motor state: bad 'parkour' fields");
		return FALSE;
	}
	if (value != LF_PARKOUR_STATE_NONE &&
	    (normal[1] != 0.0f || fabsf(sqrtf(normal[0] * normal[0] + normal[2] * normal[2]) - 1.0f) > 0.01f)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "motor state: bad 'parkour' normal");
		return FALSE;
	}
	return TRUE;
}

void
lf_motor_parkour_apply(
	LfPlayerMotor *self,
	GVariant      *state
){
	const gchar *nick;
	gint value;
	gdouble grip;
	gdouble lip;
	gdouble depth;

	lf_motor_parkour_reset(self);
	if (!g_variant_lookup(state, "state", "&s", &nick) || !lf_enum_from_nick(LF_TYPE_PARKOUR_STATE, nick, &value))
		return;
	g_variant_lookup(state, "grip", "d", &grip);
	g_variant_lookup(state, "lip-y", "d", &lip);
	g_variant_lookup(state, "depth", "d", &depth);
	read_vec3(state, "face", self->pk_hold.face);
	read_vec3(state, "normal", self->pk_hold.normal);
	self->pk_hold.result = LF_LEDGE_RESULT_LIP;
	self->pk_hold.lip_y = (gfloat)lip;
	self->pk_hold.depth = (gfloat)depth;
	self->pk_hold.hang_fits = TRUE;
	g_variant_lookup(state, "eave", "b", &self->pk_hold.eave);
	self->pk_grip = (gfloat)grip;
	set_state(self, (LfParkourState)value);
}

/* ------------------------------------------------------------------ */
/* the public parkour API of LfPlayerMotor                             */

/* a neutral input at the last step's heading */
static void
neutral_input(
	LfPlayerMotor *self,
	LfMotorInput  *in
){
	memset(in, 0, sizeof(*in));
	in->yaw = self->pk_yaw;
}

gboolean
lf_player_motor_parkour_mantle_now(LfPlayerMotor *self)
{
	LfMotorInput in;

	g_return_val_if_fail(LF_IS_PLAYER_MOTOR(self), FALSE);

	if (self->parkour_flags == LF_PARKOUR_NONE || self->pk_moving || self->swimming || self->noclip)
		return FALSE;
	neutral_input(self, &in);
	switch (self->parkour) {
	case LF_PARKOUR_STATE_HANG:
	case LF_PARKOUR_STATE_CLIMB:
		return try_climb_up(self);
	case LF_PARKOUR_STATE_NONE:
	case LF_PARKOUR_STATE_FLIGHT:
		if (self->grounded)
			return try_ground_moves(self, &in);
		return try_catch(self, &in);
	case LF_PARKOUR_STATE_MANTLE:
	case LF_PARKOUR_STATE_CLAMBER:
	case LF_PARKOUR_STATE_VAULT:
	case LF_PARKOUR_STATE_LOWER:
	case LF_PARKOUR_STATE_LEAP:
	default:
		return FALSE;
	}
}

gboolean
lf_player_motor_parkour_release(LfPlayerMotor *self)
{
	g_return_val_if_fail(LF_IS_PLAYER_MOTOR(self), FALSE);

	if (!lf_motor_parkour_holds(self) || self->pk_moving)
		return FALSE;
	let_go(self);
	return TRUE;
}

gboolean
lf_player_motor_parkour_leap(
	LfPlayerMotor *self,
	LfParkourLeap  way
){
	g_return_val_if_fail(LF_IS_PLAYER_MOTOR(self), FALSE);

	if ((self->parkour_flags & LF_PARKOUR_LEAPS) == 0 || self->pk_moving ||
	    (self->parkour != LF_PARKOUR_STATE_HANG && self->parkour != LF_PARKOUR_STATE_CLIMB))
		return FALSE;
	switch (way) {
	case LF_PARKOUR_LEAP_BACK:
		eject(self);
		return TRUE;
	case LF_PARKOUR_LEAP_UP:
		return self->parkour == LF_PARKOUR_STATE_HANG && try_leap_up(self);
	case LF_PARKOUR_LEAP_LEFT:
		return self->parkour == LF_PARKOUR_STATE_HANG && try_leap_side(self, -1.0f);
	case LF_PARKOUR_LEAP_RIGHT:
		return self->parkour == LF_PARKOUR_STATE_HANG && try_leap_side(self, 1.0f);
	default:
		return FALSE;
	}
}

gboolean
lf_player_motor_parkour_climb_down(LfPlayerMotor *self)
{
	gfloat forward[3];
	gfloat back[3];

	g_return_val_if_fail(LF_IS_PLAYER_MOTOR(self), FALSE);

	if (self->parkour != LF_PARKOUR_STATE_NONE || self->pk_moving || !self->grounded)
		return FALSE;
	/* step off the edge behind the body, backwards */
	look_dir(self->pk_yaw, forward);
	back[0] = -forward[0];
	back[1] = 0.0f;
	back[2] = -forward[2];
	return try_lower_dir(self, back);
}

gboolean
lf_player_motor_parkour_sense(
	LfPlayerMotor *self,
	LfLedge       *out
){
	gfloat dir[3];
	gfloat low;
	gfloat high;

	g_return_val_if_fail(LF_IS_PLAYER_MOTOR(self), FALSE);
	g_return_val_if_fail(out != NULL, FALSE);

	memset(out, 0, sizeof(*out));
	out->result = LF_LEDGE_RESULT_NO_WALL;
	if (self->collision == NULL)
		return FALSE;
	look_dir(self->pk_yaw, dir);
	low = self->grounded ? LF_PLAYER_MOTOR_STEP_HEIGHT : AIR_LOW;
	high = lf_parkour_reach(climb_skill(self), self->abilities.overencumbered) +
	       (self->grounded ? 0.0f : LF_PARKOUR_AIR_REACH);
	return lf_parkour_sense_ledge(self->collision, self->feet, dir, R, STAND, low, high, out);
}
