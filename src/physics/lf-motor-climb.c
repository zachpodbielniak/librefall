/*
 * lf-motor-climb.c - climbing walls, hanging from ceilings, rappelling
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Movement lane.  Ports Daggerfall Unity's ClimbingMotor, HangingMotor,
 * RappelMotor, the PlayerMoveScanner rays they use and
 * FormulaHelper.CalculateClimbingChance (Daggerfall Unity, Copyright (c)
 * Daggerfall Workshop, MIT License; see docs/licenses.org).
 *
 * Climbing (ClimbingCheck) starts when the player pushes forward
 * against a wall without sliding along it for 14 classic ticks and
 * passes a skill check of base 70 (40 to catch a wall while falling);
 * every 15 ticks of climbing (5 while slipping) a check of base 50 (20
 * to regain the hold) decides whether the player slips down the wall
 * under gravity.  A climber rises at a third of the walking speed while
 * pushing into the wall, and climbs over the top when the wall ends.
 * Without `enhancements.advanced-climbing` releasing forward lets go;
 * with it the climber also climbs down (back) and sideways (strafe),
 * lets go with jump or crouch (and may jump off: WallEject), hangs from
 * a ceiling pushed against (HangingMotor, which DFU ships disabled) and
 * rappels: walking backwards off a ledge swings the body down onto the
 * ledge's face (RappelMotor) where the climb catches it.
 *
 * Simplifications against DFU, documented in docs/physics/movement.org:
 * no corner wrapping while strafing (PlayerMoveScanner's adjacent
 * surface search), only the "down behind" rappel, no air control while
 * rappelling, and the swoop moves through the collision world instead
 * of setting the transform.
 */

#include "librefall.h"
#include "physics/lf-physics-private.h"
#include "physics/lf-player-motor-private.h"

#include <math.h>
#include <string.h>

/* ClimbingMotor's chances and check frequencies (classic ticks) */
#define START_CLIMB_CHANCE      (70)
#define CONTINUE_CLIMB_CHANCE   (50)
#define GRASP_WALL_CHANCE       (40)
#define REGAIN_HOLD_CHANCE      (20)
#define CONTINUE_FREQUENCY      (15.0f)
#define REGAIN_FREQUENCY        (5.0f)
/* CalcFrequencyAndToleranceOfWallChecks */
#define STRICT_TOLERANCE        (0.12f)
#define STRICT_FREQUENCY        (14.0f)
#define LENIENT_TOLERANCE       (0.90f)
#define GRASP_FREQUENCY         (5.0f)
#define RAPPEL_TOLERANCE        (2.0f)
/* ClimbingCheck: ground this close below the feet ends a climb down */
#define GROUND_CLEARANCE        (0.12f)
/* FormulaHelper.CalculateClimbingChance */
#define KHAJIIT_BONUS_MAX       (100)
#define MIN_CLIMB_SKILL         (5)
#define MAX_CLIMB_SKILL         (95)
#define MAX_LUCK_FACTOR         (10.0f)
/* ClimbingSkillCheck: below the water, a climb never fails */
#define UNDERWATER_FOOT_OFFSET  (0.25f)

/* HangingMotor */
#define HANG_START_TICKS        (10.0f)
#define HANG_CONTINUE_FREQUENCY (14.0f)
#define HANG_GRIP_CHANCE        (100)
#define HANG_TOLERANCE          (0.12f)
#define HANG_REACH              (0.12f)  /* ceiling within this above the head */
#define HANG_PUSH               (0.2f)
#define HANG_MIN_RISE           (0.2f)

/* RappelMotor.CurlDown and grappling */
#define SWOOP_TIME              (0.7f)
#define SWOOP_XZ                (0.17f)
#define SWOOP_DROP              (1.60f)
#define GRAPPLE_SPEED_FACTOR    (1.15f)
#define GRAPPLE_REACH           (1.0f)
#define RAPPEL_MIN_DROP         (2.90f)  /* InitialTooCloseToGround, from the centre */
#define RAPPEL_LEDGE_PROBE      (0.25f)  /* the face is searched this far below the top */
#define RAPPEL_FACE_REACH       (0.6f)
#define RAPPEL_MAX_FALLEN       (1.0f)

/* walls: a hit normal with |y| above this is a floor or a ceiling */
#define WALL_MAX_NORMAL_Y       (0.7f)
/* the lowest wall probe, above the feet */
#define WALL_FOOT_PROBE         (0.02f)

/* --- small vector helpers --- */

static void
centre_of(
	LfPlayerMotor *self,
	gfloat        *out
){
	out[0] = self->feet[0];
	out[1] = self->feet[1] + 0.5f * self->height;
	out[2] = self->feet[2];
}

static gfloat
horizontal_distance(
	const gfloat *xz,
	const gfloat *feet
){
	gfloat dx;
	gfloat dz;

	dx = feet[0] - xz[0];
	dz = feet[2] - xz[1];
	return sqrtf(dx * dx + dz * dz);
}

/* the unit horizontal part of v (FALSE when it has none) */
static gboolean
flatten(
	const gfloat *v,
	gfloat       *out
){
	gfloat length;

	length = sqrtf(v[0] * v[0] + v[2] * v[2]);
	if (length < 1e-4f)
		return FALSE;
	out[0] = v[0] / length;
	out[1] = 0.0f;
	out[2] = v[2] / length;
	return TRUE;
}

/* a ray against the world; the hit normal faces the ray's origin */
static gboolean
cast(
	LfPlayerMotor  *self,
	const gfloat   *origin,
	const gfloat   *direction,
	gfloat          distance,
	LfCollisionHit *hit
){
	LfCollisionHit local;
	LfCollisionHit *out;

	out = hit != NULL ? hit : &local;
	if (!lf_motor_raycast(self, origin, direction, distance, out))
		return FALSE;
	if (out->normal[0] * direction[0] + out->normal[1] * direction[1] +
	    out->normal[2] * direction[2] > 0.0f) {
		out->normal[0] = -out->normal[0];
		out->normal[1] = -out->normal[1];
		out->normal[2] = -out->normal[2];
	}
	return TRUE;
}

/* walkable ground within @clearance below the feet */
static gboolean
ground_within(
	LfPlayerMotor *self,
	gfloat         clearance
){
	gfloat centre[3];
	const gfloat down[3] = { 0.0f, -1.0f, 0.0f };

	if (self->collision == NULL)
		return self->feet[1] - self->plane_y <= clearance;
	centre_of(self, centre);
	return cast(self, centre, down, 0.5f * self->height + clearance, NULL);
}

/* --- skill checks and speeds --- */

/*
 * lf_motor_climbing_skill_check:
 * ClimbingMotor.ClimbingSkillCheck with FormulaHelper's chance:
 * skill (+ race bonus, doubled by the Climbing effect) clamped to
 * 5..95, chance = lerp (base, 100, skill / 100) + lerp (0, 10, luck /
 * 100); a failed d100 still succeeds with the feet under water (so
 * nobody drowns at a wall).  Every check tallies Climbing.
 */
gboolean
lf_motor_climbing_skill_check(
	LfPlayerMotor *self,
	gint           base_chance
){
	gint skill;
	gint chance;
	gfloat luck_factor;
	gfloat t;
	gfloat surface;
	LfHookEvent *formula;

	g_signal_emit(self, lf_player_motor_signals[LF_MOTOR_SIGNAL_SKILL_USED], 0, (gint)LF_SKILL_CLIMBING);
	if (self->override_skill)
		return TRUE;

	skill = self->abilities.climbing + CLAMP(self->abilities.climbing_bonus, 0, KHAJIIT_BONUS_MAX);
	if ((self->magic & LF_ENTITY_EFFECT_FLAGS_ENHANCED_CLIMBING) != 0)
		skill *= 2;
	skill = CLAMP(skill, MIN_CLIMB_SKILL, MAX_CLIMB_SKILL);
	luck_factor = MAX_LUCK_FACTOR * CLAMP((gfloat)self->abilities.luck * 0.01f, 0.0f, 1.0f);
	t = (gfloat)skill * 0.01f;
	chance = (gint)((gfloat)base_chance + ((gfloat)100 - (gfloat)base_chance) * t + luck_factor);

	/* M11 (U11.3): mods may change the chance (0 always fails, 100
	 * always holds); "base" is the check's own, "skill" the clamped one */
	formula = lf_formula_hooks_begin(LF_HOOK_FORMULA_CLIMB);
	if (formula != NULL) {
		lf_hook_event_set_int(formula, "base", base_chance);
		lf_hook_event_set_int(formula, "skill", skill);
		chance = CLAMP(lf_formula_hooks_finish_int(formula, chance), 0, 100);
	}

	/* Dice100.FailedRoll */
	if (lf_random_dice100(self->random) > chance) {
		if (lf_motor_water_surface(self, self->feet, &surface) &&
		    self->feet[1] - UNDERWATER_FOOT_OFFSET < surface)
			return TRUE;
		return FALSE;
	}
	return TRUE;
}

/* PlayerSpeedChanger.GetClimbingSpeed: a third of the speed, doubled by the effect */
gfloat
lf_motor_climbing_speed(LfPlayerMotor *self)
{
	gfloat boost;

	boost = (self->magic & LF_ENTITY_EFFECT_FLAGS_ENHANCED_CLIMBING) != 0 ? 2.0f : 1.0f;
	return self->speed / 3.0f * boost;
}

/* --- climbing (ClimbingMotor) --- */

/* PlayerMoveScanner.SetHitSomethingInFront */
static gboolean
hit_something_in_front(
	LfPlayerMotor      *self,
	const LfMotorInput *input
){
	gfloat centre[3];
	gfloat dir[3];
	gfloat right[3];

	if (self->climbing && (self->wall_dir[0] != 0.0f || self->wall_dir[2] != 0.0f))
		memcpy(dir, self->wall_dir, sizeof(dir));
	else
		lf_motor_heading_vectors(input->yaw, dir, right);
	centre_of(self, centre);
	return cast(self, centre, dir, LF_PLAYER_MOTOR_RADIUS + 0.1f, NULL);
}

/*
 * get_climbed_wall_info:
 * GetClimbedWallInfo: the wall in the grab direction (the heading until
 * a wall was found) at the feet, the middle and the head of the
 * capsule, within its radius plus 0.1 of its surface; a hit turns the
 * grab direction to face it.
 */
static void
get_climbed_wall_info(
	LfPlayerMotor      *self,
	const LfMotorInput *input
){
	static const gfloat heights[3] = { 0.1f, 0.5f, 0.9f };
	gfloat dir[3];
	gfloat right[3];
	guint i;

	if (self->wall_dir[0] == 0.0f && self->wall_dir[2] == 0.0f) {
		if (self->rappel_stage != LF_RAPPEL_INACTIVE)
			memcpy(dir, self->grapple_dir, sizeof(dir));
		else
			lf_motor_heading_vectors(input->yaw, dir, right);
	} else {
		memcpy(dir, self->wall_dir, sizeof(dir));
	}

	for (i = 0; i < G_N_ELEMENTS(heights); i++) {
		LfCollisionHit hit;
		gfloat origin[3];
		gfloat into[3];

		origin[0] = self->feet[0];
		origin[1] = self->feet[1] + heights[i] * self->height;
		origin[2] = self->feet[2];
		if (!cast(self, origin, dir, 2.0f * LF_PLAYER_MOTOR_RADIUS + 0.1f, &hit))
			continue;
		if (fabsf(hit.normal[1]) > WALL_MAX_NORMAL_Y)
			continue;
		into[0] = -hit.normal[0];
		into[1] = 0.0f;
		into[2] = -hit.normal[2];
		if (flatten(into, self->wall_dir))
			return;
	}
	if (self->wall_dir[0] == 0.0f && self->wall_dir[2] == 0.0f)
		memcpy(self->wall_dir, dir, sizeof(self->wall_dir));
}

/*
 * wall_against:
 * A wall in the grab direction within the capsule radius + 0.1 of its
 * axis, from just above the feet to near the head (the side of the
 * capsule touches it).
 */
static gboolean
wall_against(LfPlayerMotor *self)
{
	static const gfloat heights[4] = { 0.0f, 0.1f, 0.5f, 0.9f };
	guint i;

	if (self->wall_dir[0] == 0.0f && self->wall_dir[2] == 0.0f)
		return FALSE;
	for (i = 0; i < G_N_ELEMENTS(heights); i++) {
		LfCollisionHit hit;
		gfloat origin[3];

		origin[0] = self->feet[0];
		origin[1] = self->feet[1] + MAX(heights[i] * self->height, WALL_FOOT_PROBE);
		origin[2] = self->feet[2];
		if (cast(self, origin, self->wall_dir, LF_PLAYER_MOTOR_RADIUS + 0.1f, &hit) &&
		    fabsf(hit.normal[1]) <= WALL_MAX_NORMAL_Y)
			return TRUE;
	}
	return FALSE;
}

/*
 * climb_movement:
 * ClimbMovement.  Holding on: up at the climbing speed while pushing
 * into the wall at the full speed (advanced: back climbs down, strafing
 * moves along the wall, and with nothing in front any more the climber
 * goes up without further checks: the top is reached); slipping: the
 * fall goes on under gravity.
 */
static void
climb_movement(
	LfPlayerMotor      *self,
	const LfMotorInput *input,
	gfloat              delta
){
	LfCollisionMove move;
	gfloat motion[3];
	guint k;

	if (!self->slipping) {
		gfloat climb;
		gboolean forward;
		gboolean backward;

		climb = lf_motor_climbing_speed(self);
		forward = input->forward > 0.0f;
		backward = input->forward < 0.0f;
		memset(self->move, 0, sizeof(self->move));

		if (self->advanced_climbing) {
			gboolean in_front;

			in_front = hit_something_in_front(self, input);
			if (!backward && (forward || !in_front)) {
				if (!self->override_skill)
					self->override_skill = !in_front;
				self->move[1] = climb;
			} else if (backward) {
				self->move[1] = -climb;
			}

			/* strafing: the heading's right, along the wall */
			if (input->right != 0.0f) {
				gfloat heading[3];
				gfloat right[3];
				gfloat along[3];
				gfloat dot;

				lf_motor_heading_vectors(input->yaw, heading, right);
				dot = right[0] * self->wall_dir[0] + right[2] * self->wall_dir[2];
				along[0] = right[0] - dot * self->wall_dir[0];
				along[1] = 0.0f;
				along[2] = right[2] - dot * self->wall_dir[2];
				if (flatten(along, along)) {
					gfloat sign;

					sign = input->right > 0.0f ? 1.0f : -1.0f;
					self->move[0] += along[0] * climb * sign;
					self->move[2] += along[2] * climb * sign;
				}
			}
			self->move[0] += self->wall_dir[0] * self->speed;
			self->move[2] += self->wall_dir[2] * self->speed;
		} else {
			self->move[0] = self->wall_dir[0] * self->speed;
			self->move[2] = self->wall_dir[2] * self->speed;
			self->move[1] = climb;
		}
	} else {
		/* AcrobatMotor.CheckInitFall + ApplyGravity */
		lf_motor_init_fall(self);
		self->move[1] -= LF_PLAYER_MOTOR_GRAVITY * delta;
	}

	for (k = 0; k < 3; k++)
		motion[k] = self->move[k] * delta;
	lf_motor_move(self, motion, 0.0f, FALSE, &move);
	if (move.hit_ceiling && self->move[1] > 0.0f)
		self->move[1] = 0.0f;

	/*
	 * DFU reads CollisionFlags.Sides of this move.  The capsule mover
	 * resolves a push into a wall it already touches by depenetration
	 * as often as by a blocked sweep, so the wall counts as touched
	 * while any part of the capsule's side is against it.
	 */
	if (!self->touch_sides)
		self->touch_sides = wall_against(self);
}

/* StopClimbing, keeping the push into the wall as momentum for the top */
static void
stop_climbing(LfPlayerMotor *self)
{
	if (self->climbing) {
		self->move[0] = self->wall_dir[0] * self->speed;
		self->move[1] = 0.0f;
		self->move[2] = self->wall_dir[2] * self->speed;
		/* a climber who held on starts any fall from here */
		if (!self->slipping)
			self->falling = FALSE;
	}
	self->climbing = FALSE;
	self->climb_start_timer = 0.0f;
}

static void
start_climbing(LfPlayerMotor *self)
{
	if (self->climbing)
		return;
	self->climbing = TRUE;
	self->jumping = FALSE;
}

/*
 * frequency_and_tolerance:
 * CalcFrequencyAndToleranceOfWallChecks: a rappel attaches at once and
 * anywhere near, a falling grab or a release from a ceiling is lenient,
 * a climb from the ground must be very intentional.
 */
static void
frequency_and_tolerance(
	LfPlayerMotor *self,
	gboolean       airborne_grasp,
	gfloat        *tolerance,
	gfloat        *frequency
){
	*tolerance = STRICT_TOLERANCE;
	*frequency = STRICT_FREQUENCY;
	if (!self->advanced_climbing)
		return;
	if (self->rappel_stage != LF_RAPPEL_INACTIVE) {
		*tolerance = RAPPEL_TOLERANCE;
		*frequency = 0.0f;
	} else if (airborne_grasp) {
		*tolerance = LENIENT_TOLERANCE;
		*frequency = GRASP_FREQUENCY;
	} else if (self->released_from_ceiling) {
		*tolerance = LENIENT_TOLERANCE;
		*frequency = 0.0f;
	}
}

/*
 * head_against_ceiling:
 * ClimbingCheck's nudge when the climber's head hits something: away
 * from the wall when the space right at the wall is open above, further
 * away and up when only the space behind is.
 */
static void
head_against_ceiling(LfPlayerMotor *self)
{
	LfCollisionMove move;
	gfloat centre[3];
	gfloat front[3];
	gfloat back[3];
	gfloat motion[3];
	const gfloat up[3] = { 0.0f, 1.0f, 0.0f };
	guint k;

	centre_of(self, centre);
	for (k = 0; k < 3; k++) {
		front[k] = centre[k] + self->wall_dir[k] * LF_PLAYER_MOTOR_RADIUS * 0.9f;
		back[k] = centre[k] - self->wall_dir[k] * LF_PLAYER_MOTOR_RADIUS * 0.1f;
	}
	if (!cast(self, front, up, 0.5f * self->height + 0.3f, NULL)) {
		for (k = 0; k < 3; k++)
			motion[k] = -self->wall_dir[k] * 0.1f;
	} else if (!cast(self, back, up, 0.5f * self->height + 0.5f, NULL)) {
		for (k = 0; k < 3; k++)
			motion[k] = -self->wall_dir[k] * 0.4f;
		motion[1] += 0.3f;
	} else {
		return;
	}
	lf_motor_move(self, motion, 0.0f, FALSE, &move);
}

gboolean
lf_motor_climbing_check(
	LfPlayerMotor      *self,
	const LfMotorInput *input,
	gfloat              delta
){
	gboolean forward;
	gboolean backward;
	gboolean airborne_grasp;
	gboolean too_close;
	gboolean abort;
	gboolean stationary;
	gboolean touching_sides;
	gboolean slipped_to_ground;
	gboolean non_orthogonal;
	gboolean holding;
	gfloat tolerance;
	gfloat frequency;

	forward = input->forward > 0.0f;
	backward = input->forward < 0.0f;
	airborne_grasp = !self->climbing && !self->slipping && self->falling;
	too_close = ((self->climbing && (backward || self->slipping)) || airborne_grasp) &&
	            ground_within(self, GROUND_CLEARANCE);
	frequency_and_tolerance(self, airborne_grasp, &tolerance, &frequency);

	if (self->advanced_climbing)
		abort = input->crouch || input->jump;
	else
		abort = !forward;
	self->wall_eject = FALSE;

	/* released from a ceiling: drift forward onto the wall in front */
	if (self->released_from_ceiling && !self->climbing) {
		LfCollisionMove move;
		gfloat heading[3];
		gfloat right[3];
		guint k;

		self->override_skill = TRUE;
		lf_motor_heading_vectors(input->yaw, heading, right);
		for (k = 0; k < 3; k++)
			heading[k] *= delta;
		lf_motor_move(self, heading, 0.0f, FALSE, &move);
	}
	if (self->touch_sides)
		self->released_from_ceiling = FALSE;

	stationary = horizontal_distance(self->last_horizontal, self->feet) < tolerance;
	touching_sides = self->touch_sides;
	slipped_to_ground = self->slipping && self->touch_below;
	non_orthogonal = !self->climbing && forward && !stationary;
	holding = self->climbing || forward || airborne_grasp;

	if (self->climbing && self->touch_above)
		head_against_ceiling(self);

	if (self->climbing && self->touch_restore && !touching_sides)
		touching_sides = TRUE;
	else
		self->touch_restore = FALSE;

	self->was_climbing = self->climbing;

	if (abort || !holding || (!touching_sides && !self->released_from_ceiling) ||
	    self->hanging || slipped_to_ground || too_close || non_orthogonal) {
		if (self->climbing && abort && self->advanced_climbing)
			self->wall_eject = TRUE;
		stop_climbing(self);
		self->released_from_ceiling = FALSE;
		self->last_horizontal[0] = self->feet[0];
		self->last_horizontal[1] = self->feet[2];
	} else {
		/* count down to the start and the continue checks */
		if (self->climb_start_timer <= LF_PLAYER_MOTOR_CLASSIC_TICK * frequency) {
			self->climb_start_timer += delta;
		} else if (!self->climbing) {
			if (!airborne_grasp || self->released_from_ceiling) {
				if (lf_motor_climbing_skill_check(self, START_CLIMB_CHANCE))
					start_climbing(self);
			} else if (lf_motor_climbing_skill_check(self, GRASP_WALL_CHANCE)) {
				start_climbing(self);
			} else {
				self->climb_start_timer = 0.0f;
			}
		}

		if (self->climbing) {
			gfloat every;

			every = LF_PLAYER_MOTOR_CLASSIC_TICK *
			        (self->slipping ? REGAIN_FREQUENCY : CONTINUE_FREQUENCY);
			if (self->climb_continue_timer <= every) {
				self->climb_continue_timer += delta;
			} else {
				self->climb_continue_timer = 0.0f;
				if (input->forward == 0.0f && input->right == 0.0f)
					self->slipping = FALSE;
				else if (self->slipping)
					self->slipping = !lf_motor_climbing_skill_check(self, REGAIN_HOLD_CHANCE);
				else
					self->slipping = !lf_motor_climbing_skill_check(self, CONTINUE_CLIMB_CHANCE);
			}
		}
	}

	if (self->climbing) {
		get_climbed_wall_info(self, input);
		climb_movement(self, input, delta);
		/* acrobatMotor.Falling = isSlipping */
		if (!self->slipping)
			self->falling = FALSE;
		return TRUE;
	}
	if (self->rappel_stage == LF_RAPPEL_INACTIVE) {
		self->slipping = FALSE;
		self->override_skill = FALSE;
		memset(self->wall_dir, 0, sizeof(self->wall_dir));
	}
	return FALSE;
}

/* --- hanging (HangingMotor, advanced climbing) --- */

/* a ceiling within reach above the head (IsWithinHangingDistance) */
static gboolean
ceiling_within_reach(
	LfPlayerMotor  *self,
	LfCollisionHit *hit
){
	gfloat top[3];
	const gfloat up[3] = { 0.0f, 1.0f, 0.0f };

	if (self->touch_above && hit == NULL)
		return TRUE;
	top[0] = self->feet[0];
	top[1] = self->feet[1] + self->height - 0.05f;
	top[2] = self->feet[2];
	return cast(self, top, up, HANG_REACH + 0.05f, hit);
}

static void
cancel_hanging(LfPlayerMotor *self)
{
	self->hanging = FALSE;
	self->hang_start_timer = 0.0f;
}

static void
start_hanging(LfPlayerMotor *self)
{
	if (self->hanging)
		return;
	self->hanging = TRUE;
	self->losing_grip = FALSE;
	stop_climbing(self);
	memset(self->move, 0, sizeof(self->move));
}

/*
 * hang_move:
 * HangMoveDirection: along the ceiling at the climbing speed (forward,
 * back, strafe), pressed into it; still, a tiny rise keeps contact.
 */
static void
hang_move(
	LfPlayerMotor      *self,
	const LfMotorInput *input,
	gfloat              delta
){
	LfCollisionHit hit;
	LfCollisionMove move;
	gfloat heading[3];
	gfloat right[3];
	gfloat want[3];
	gfloat motion[3];
	gfloat dot;
	gfloat length;
	gfloat speed;
	guint k;

	if (!ceiling_within_reach(self, &hit)) {
		hit.normal[0] = 0.0f;
		hit.normal[1] = -1.0f;
		hit.normal[2] = 0.0f;
	}
	speed = lf_motor_climbing_speed(self);
	lf_motor_heading_vectors(input->yaw, heading, right);
	for (k = 0; k < 3; k++)
		want[k] = heading[k] * (input->forward > 0.0f ? 1.0f : input->forward < 0.0f ? -1.0f : 0.0f) +
		          right[k] * (input->right > 0.0f ? 1.0f : input->right < 0.0f ? -1.0f : 0.0f);

	if (want[0] != 0.0f || want[2] != 0.0f) {
		dot = want[0] * hit.normal[0] + want[1] * hit.normal[1] + want[2] * hit.normal[2];
		for (k = 0; k < 3; k++)
			want[k] -= dot * hit.normal[k];
		length = sqrtf(want[0] * want[0] + want[1] * want[1] + want[2] * want[2]);
		for (k = 0; k < 3; k++)
			want[k] = (length > 1e-4f ? want[k] / length * speed : 0.0f) -
			          hit.normal[k] * HANG_PUSH * speed;
		want[1] = MAX(want[1], HANG_MIN_RISE);
	} else {
		want[0] = 0.0f;
		want[1] = 0.001f;
		want[2] = 0.0f;
	}
	for (k = 0; k < 3; k++) {
		self->move[k] = want[k];
		motion[k] = want[k] * delta;
	}
	lf_motor_move(self, motion, 0.0f, FALSE, &move);
}

gboolean
lf_motor_hanging_checks(
	LfPlayerMotor      *self,
	const LfMotorInput *input,
	gfloat              delta
){
	gboolean forward;
	gboolean touching_above;
	gboolean abort;
	gboolean stationary;
	gboolean pushing_climbing;
	gboolean pushing_rappel;
	gboolean hang;

	if (!self->advanced_climbing) {
		cancel_hanging(self);
		return FALSE;
	}

	forward = input->forward > 0.0f;
	touching_above = ceiling_within_reach(self, NULL);
	abort = input->crouch || input->jump;
	stationary = horizontal_distance(self->hang_last_horizontal, self->feet) < HANG_TOLERANCE;
	pushing_climbing = self->climbing && !self->hanging && touching_above && forward && stationary;
	pushing_rappel = self->rappel_stage != LF_RAPPEL_INACTIVE && !self->hanging && touching_above;

	/* HangingTransition */
	hang = FALSE;
	if (pushing_climbing) {
		if (self->hang_start_timer <= LF_PLAYER_MOTOR_CLASSIC_TICK * HANG_START_TICKS) {
			self->hang_start_timer += delta;
		} else {
			start_hanging(self);
			self->hang_start_timer = 0.0f;
			hang = TRUE;
		}
	} else if (pushing_rappel) {
		start_hanging(self);
		self->rappel_stage = LF_RAPPEL_INACTIVE;
		self->hang_start_timer = 0.0f;
		hang = TRUE;
	} else if (self->hanging) {
		hang = TRUE;
	} else {
		cancel_hanging(self);
		self->hang_last_horizontal[0] = self->feet[0];
		self->hang_last_horizontal[1] = self->feet[2];
	}

	if (abort || !touching_above) {
		if (self->hanging) {
			/* let go: the fall starts here */
			cancel_hanging(self);
			self->falling = FALSE;
			lf_motor_init_fall(self);
		}
		self->hang_last_horizontal[0] = self->feet[0];
		self->hang_last_horizontal[1] = self->feet[2];
	} else if (hang) {
		gfloat every;

		/* grip checks at chance 100 always hold, but they train Climbing */
		every = LF_PLAYER_MOTOR_CLASSIC_TICK * (self->losing_grip ? REGAIN_FREQUENCY : HANG_CONTINUE_FREQUENCY);
		if (self->hang_continue_timer <= every) {
			self->hang_continue_timer += delta;
		} else {
			self->hang_continue_timer = 0.0f;
			self->losing_grip = !lf_motor_climbing_skill_check(self, HANG_GRIP_CHANCE);
		}
	}

	if (self->hanging) {
		hang_move(self, input, delta);
		self->falling = FALSE;
		return TRUE;
	}
	return FALSE;
}

/* --- rappelling (RappelMotor, advanced climbing) --- */

static void
reset_rappel(LfPlayerMotor *self)
{
	self->rappel_stage = LF_RAPPEL_INACTIVE;
	self->rappel_timer = 0.0f;
	self->grapple_measured = FALSE;
}

/*
 * find_ledge_face:
 * The scanner's BelowBehindWall, for a player who walked backwards off
 * a ledge: the face below the ledge top, in front of the player (the
 * way they came from).
 */
static gboolean
find_ledge_face(
	LfPlayerMotor      *self,
	const LfMotorInput *input,
	gfloat             *grab
){
	LfCollisionHit hit;
	gfloat heading[3];
	gfloat right[3];
	gfloat origin[3];
	gfloat into[3];

	lf_motor_heading_vectors(input->yaw, heading, right);
	origin[0] = self->feet[0];
	origin[1] = MIN(self->feet[1], self->fall_start) - RAPPEL_LEDGE_PROBE;
	origin[2] = self->feet[2];
	if (!cast(self, origin, heading, LF_PLAYER_MOTOR_RADIUS + RAPPEL_FACE_REACH, &hit))
		return FALSE;
	if (fabsf(hit.normal[1]) > WALL_MAX_NORMAL_Y)
		return FALSE;
	into[0] = -hit.normal[0];
	into[1] = 0.0f;
	into[2] = -hit.normal[2];
	return flatten(into, grab);
}

/* InitialTooCloseToGround: the drop below must be worth a rappel */
static gboolean
too_close_to_ground(LfPlayerMotor *self)
{
	gfloat drop;

	drop = RAPPEL_MIN_DROP - 0.5f * self->height;
	if (self->collision == NULL)
		return self->feet[1] - self->plane_y < drop;
	return lf_collision_world_probe_ground(self->collision, self->feet, drop, NULL);
}

gboolean
lf_motor_rappel_checks(
	LfPlayerMotor      *self,
	const LfMotorInput *input,
	gfloat              delta
){
	gboolean allowed;

	if (self->rappel_stage != LF_RAPPEL_INACTIVE && self->touch_below) {
		reset_rappel(self);
		return FALSE;
	}

	/* InitialSetRappelType: walking backwards off a ledge */
	allowed = self->advanced_climbing && !self->was_climbing && !self->climbing &&
	          input->forward < 0.0f && !self->slipping && self->falling && !self->jumping &&
	          self->fall_start - self->feet[1] < RAPPEL_MAX_FALLEN;
	if (allowed && self->rappel_stage == LF_RAPPEL_INACTIVE) {
		gfloat grab[3];

		if (find_ledge_face(self, input, grab) && !too_close_to_ground(self)) {
			memcpy(self->grapple_dir, grab, sizeof(self->grapple_dir));
			memcpy(self->swoop_base, self->feet, sizeof(self->swoop_base));
			self->rappel_timer = 0.0f;
			self->grapple_measured = FALSE;
			self->rappel_stage = LF_RAPPEL_SWOOPING;
		}
	}

	if (self->rappel_stage == LF_RAPPEL_SWOOPING) {
		LfCollisionMove move;
		gfloat target[3];
		gfloat motion[3];
		gfloat t;
		gfloat s;
		guint k;

		/* CurlDown: drop 1.6 over 0.7 s, swinging out from the face */
		g_signal_emit(self, lf_player_motor_signals[LF_MOTOR_SIGNAL_SKILL_USED], 0,
		              (gint)LF_SKILL_CLIMBING);
		self->rappel_timer += delta;
		if (self->rappel_timer <= SWOOP_TIME) {
			t = self->rappel_timer / SWOOP_TIME;
			s = sinf((gfloat)G_PI * t);
			target[0] = self->swoop_base[0] - self->grapple_dir[0] * SWOOP_XZ * s;
			target[1] = self->swoop_base[1] - SWOOP_DROP * t;
			target[2] = self->swoop_base[2] - self->grapple_dir[2] * SWOOP_XZ * s;
			for (k = 0; k < 3; k++)
				motion[k] = target[k] - self->feet[k];
			lf_motor_move(self, motion, 0.0f, FALSE, &move);
		} else {
			self->rappel_stage = LF_RAPPEL_GRAPPLING;
		}
		/* the swing is not a fall */
		self->falling = TRUE;
		self->fall_start = self->feet[1];
		memset(self->move, 0, sizeof(self->move));
	}

	if (self->rappel_stage == LF_RAPPEL_GRAPPLING) {
		if (!self->grapple_measured) {
			self->grapple_measured = TRUE;
			self->grapple_start[0] = self->feet[0];
			self->grapple_start[1] = self->feet[2];
		}
		if (!self->hanging && !self->climbing &&
		    horizontal_distance(self->grapple_start, self->feet) < GRAPPLE_REACH) {
			LfCollisionMove move;
			gfloat motion[3];
			gfloat speed;
			guint k;

			/* towards the face at the base speed * 1.15 */
			speed = lf_motor_walk_speed(self) * GRAPPLE_SPEED_FACTOR;
			for (k = 0; k < 3; k++)
				motion[k] = self->grapple_dir[k] * speed * delta;
			lf_motor_move(self, motion, 0.0f, FALSE, &move);
			self->falling = TRUE;
			self->fall_start = self->feet[1];
		} else {
			reset_rappel(self);
		}
	}
	return self->rappel_stage != LF_RAPPEL_INACTIVE;
}

void
lf_motor_climb_reset(LfPlayerMotor *self)
{
	self->climbing = FALSE;
	self->was_climbing = FALSE;
	self->slipping = FALSE;
	self->released_from_ceiling = FALSE;
	self->override_skill = FALSE;
	self->wall_eject = FALSE;
	self->touch_restore = FALSE;
	self->climb_start_timer = 0.0f;
	self->climb_continue_timer = 0.0f;
	self->last_horizontal[0] = self->feet[0];
	self->last_horizontal[1] = self->feet[2];
	memset(self->wall_dir, 0, sizeof(self->wall_dir));
	self->hanging = FALSE;
	self->losing_grip = FALSE;
	self->hang_start_timer = 0.0f;
	self->hang_continue_timer = 0.0f;
	self->hang_last_horizontal[0] = self->feet[0];
	self->hang_last_horizontal[1] = self->feet[2];
	reset_rappel(self);
}
