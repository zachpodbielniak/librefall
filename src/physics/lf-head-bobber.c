/*
 * lf-head-bobber.c - first-person head bob and landing bounce
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Movement lane.  Ports Daggerfall Unity's HeadBobber (Copyright (c)
 * Daggerfall Workshop, MIT License; see docs/licenses.org).  Offsets
 * are relative to the rest eye (DFU's restPos is the camera's local
 * position).  One deviation: DFU's Update returns while airborne before
 * ApplySimpleBouncing could notice the lost ground, so its landing
 * bounce only ever fires in water; here leaving the ground primes it,
 * as the code intends (see docs/physics/movement.org).
 */

#include "librefall.h"

#include <math.h>
#include <string.h>

/* PlayerFootsteps.WalkStepInterval / 2 */
#define BOB_SPEED          (LF_PLAYER_MOTOR_STEP_INTERVAL / 2.0f)
/* the stop transition, seconds */
#define END_TIMER_MAX      (0.5f)
/* ApplySimpleBouncing */
#define BOUNCE_MAX         (0.17f)
#define BOUNCE_TIME        (0.10f)
#define SWIM_UP_SPEED      (0.40f)
#define SWIM_DOWN_SPEED    (0.10f)
/* a body slower than this stands still */
#define MOVING_SPEED       (0.05f)

struct _LfHeadBobber {
	GObject    parent_instance;

	LfBobStyle style;
	gfloat     timer;
	gfloat     begin_timer;
	gfloat     end_timer;
	gboolean   stopping;
	gboolean   ready_to_bounce;
	gfloat     bounce_down;
	gfloat     bounce_up;
	gfloat     offset[2];
	gfloat     nod[2];
	gfloat     bob_x;
	gfloat     bob_y;
	gfloat     nod_x;
	gfloat     nod_y;
};

G_DEFINE_ENUM_TYPE(LfBobStyle, lf_bob_style,
	G_DEFINE_ENUM_VALUE(LF_BOB_STYLE_CROUCHING, "crouching"),
	G_DEFINE_ENUM_VALUE(LF_BOB_STYLE_WALKING, "walking"),
	G_DEFINE_ENUM_VALUE(LF_BOB_STYLE_RUNNING, "running"),
	G_DEFINE_ENUM_VALUE(LF_BOB_STYLE_HORSE, "horse"),
	G_DEFINE_ENUM_VALUE(LF_BOB_STYLE_SWIMMING, "swimming"))

G_DEFINE_FINAL_TYPE(LfHeadBobber, lf_head_bobber, G_TYPE_OBJECT)

static void
lf_head_bobber_class_init(LfHeadBobberClass *klass)
{
	(void)klass;
}

static void
lf_head_bobber_init(LfHeadBobber *self)
{
	lf_head_bobber_reset(self);
}

LfHeadBobber *
lf_head_bobber_new(void)
{
	return (LfHeadBobber *)g_object_new(LF_TYPE_HEAD_BOBBER, NULL);
}

/*
 * lf_head_bobber_reset:
 * The camera at rest; the timer at pi / 2, the crest of the sine, so
 * the first step pushes the view up (HeadBobber's initial timer).
 */
void
lf_head_bobber_reset(LfHeadBobber *self)
{
	g_return_if_fail(LF_IS_HEAD_BOBBER(self));

	self->style = LF_BOB_STYLE_WALKING;
	self->timer = (gfloat)G_PI / 2.0f;
	self->begin_timer = 0.0f;
	self->end_timer = 0.0f;
	self->stopping = FALSE;
	self->ready_to_bounce = FALSE;
	self->bounce_down = 0.0f;
	self->bounce_up = 0.0f;
	memset(self->offset, 0, sizeof(self->offset));
	memset(self->nod, 0, sizeof(self->nod));
}

/* SetParamsForBobbingStyle */
static void
set_params(LfHeadBobber *self)
{
	switch (self->style) {
	case LF_BOB_STYLE_CROUCHING:
		self->bob_x = 0.08f;
		self->bob_y = 0.07f;
		self->nod_x = 0.5f;
		self->nod_y = 0.2f;
		break;
	case LF_BOB_STYLE_RUNNING:
		self->bob_x = 0.09f;
		self->bob_y = 0.11f;
		self->nod_x = 0.6f;
		self->nod_y = 0.15f;
		break;
	case LF_BOB_STYLE_HORSE:
		self->bob_x = 0.03f;
		self->bob_y = 0.115f;
		self->nod_x = 0.2f;
		self->nod_y = 0.1f;
		break;
	case LF_BOB_STYLE_SWIMMING:
		self->bob_x = 0.0f;
		self->bob_y = 0.0f;
		self->nod_x = 0.0f;
		self->nod_y = 0.0f;
		break;
	case LF_BOB_STYLE_WALKING:
	default:
		self->bob_x = 0.045f;
		self->bob_y = 0.062f;
		self->nod_x = 0.25f;
		self->nod_y = 0.1f;
		break;
	}
}

/* PlotPath: a sideways cosine and a parabola-like |sine| up */
static void
plot_path(
	LfHeadBobber *self,
	gfloat       *out
){
	out[0] = cosf(self->timer) * self->bob_x;
	out[1] = fabsf(sinf(self->timer) * self->bob_y);
}

/*
 * PlotRotation: Unity's (|sin| nodX, -sin nodY) degrees, i.e. a nod down
 * and a turn; Unity's positive X rotation looks down and its positive Y
 * turns right, while librefall's pitch is positive up and its yaw turns
 * left (yaw 90 faces +X with -X on the right), so both signs flip.
 */
static void
plot_rotation(
	LfHeadBobber *self,
	gfloat       *out
){
	out[0] = -fabsf(sinf(self->timer) * self->nod_x);
	out[1] = sinf(self->timer) * self->nod_y;
}

/* ApplySimpleBouncing: a dip of 0.17 down and back when the ground (or water) catches the body */
static void
apply_bounce(
	LfHeadBobber *self,
	gboolean      grounded,
	gboolean      swimming,
	gfloat        delta,
	gfloat       *offset
){
	gfloat up_speed;
	gfloat down_speed;
	gfloat t;

	up_speed = swimming ? SWIM_UP_SPEED : 1.0f;
	down_speed = swimming ? SWIM_DOWN_SPEED : 1.0f;

	if ((!grounded || swimming) && !self->ready_to_bounce) {
		self->ready_to_bounce = TRUE;
		self->bounce_up = 0.0f;
		self->bounce_down = 0.0f;
	} else if (self->ready_to_bounce && (grounded || swimming)) {
		if (self->bounce_down < BOUNCE_TIME) {
			self->bounce_down += delta * down_speed;
			t = MIN(self->bounce_down / BOUNCE_TIME, 1.0f);
			offset[1] = -BOUNCE_MAX * t;
		} else if (self->bounce_up < BOUNCE_TIME) {
			self->bounce_up += delta * up_speed;
			t = MIN(self->bounce_up / BOUNCE_TIME, 1.0f);
			offset[1] = -BOUNCE_MAX + BOUNCE_MAX * t;
		} else {
			self->ready_to_bounce = FALSE;
		}
	}
}

/*
 * lf_head_bobber_update:
 * HeadBobber.Update + getNewPos.
 */
void
lf_head_bobber_update(
	LfHeadBobber  *self,
	LfPlayerMotor *motor,
	gboolean       enabled,
	gfloat         delta
){
	LfMotorMode mode;
	LfMotorState state;
	gfloat velocity[3];
	gfloat position[2];
	gfloat rotation[2];
	gfloat speed;
	gfloat increment;
	gboolean swimming;
	gboolean grounded;

	g_return_if_fail(LF_IS_HEAD_BOBBER(self));
	g_return_if_fail(LF_IS_PLAYER_MOTOR(motor));

	if (!isfinite(delta) || delta <= 0.0f)
		return;
	if (!enabled) {
		lf_head_bobber_reset(self);
		return;
	}

	mode = lf_player_motor_get_mode(motor);
	if (mode == LF_MOTOR_MODE_CLIMB || mode == LF_MOTOR_MODE_HANG || mode == LF_MOTOR_MODE_RAPPEL ||
	    mode == LF_MOTOR_MODE_LEVITATE || mode == LF_MOTOR_MODE_NOCLIP || mode == LF_MOTOR_MODE_PARKOUR)
		return;
	swimming = lf_player_motor_get_water_depth(motor) >= LF_WATER_DEPTH_SWIMMING;
	grounded = lf_player_motor_is_grounded(motor);
	if (!grounded && !swimming) {
		/* primes the landing bounce (see the file comment) */
		if (!self->ready_to_bounce) {
			self->ready_to_bounce = TRUE;
			self->bounce_up = 0.0f;
			self->bounce_down = 0.0f;
		}
		return;
	}

	/* GetBobbingStyle */
	state = lf_player_motor_get_state(motor);
	if (swimming)
		self->style = LF_BOB_STYLE_SWIMMING;
	else if (state == LF_MOTOR_STATE_RUN)
		self->style = LF_BOB_STYLE_RUNNING;
	else if (state == LF_MOTOR_STATE_CROUCH)
		self->style = LF_BOB_STYLE_CROUCHING;
	/* M7 parity (U7.3): a rider bobs as a horse (DFU IsRiding) */
	else if (lf_player_motor_get_ride_base(motor) > 0.0f)
		self->style = LF_BOB_STYLE_HORSE;
	else
		self->style = LF_BOB_STYLE_WALKING;
	set_params(self);

	lf_player_motor_get_velocity(motor, velocity);
	speed = sqrtf(velocity[0] * velocity[0] + velocity[2] * velocity[2]);
	increment = speed * BOB_SPEED * delta;
	position[0] = 0.0f;
	position[1] = 0.0f;
	rotation[0] = 0.0f;
	rotation[1] = 0.0f;

	if (speed > MOVING_SPEED) {
		/* moving: restarting from a stop restarts at pi */
		if (self->end_timer > 0.0f) {
			self->end_timer = 0.0f;
			self->timer = (gfloat)G_PI;
		}
		self->timer += increment;
		self->begin_timer += increment;
		plot_path(self, position);
		plot_rotation(self, rotation);
		if (self->begin_timer <= (gfloat)G_PI) {
			gfloat t;

			/* InterpolateBeginTransition: ease out of rest */
			t = fmodf(self->timer, (gfloat)G_PI) / (gfloat)G_PI;
			position[0] *= t;
			position[1] *= t;
		}
		self->stopping = TRUE;
		self->end_timer = 0.0f;
	} else if (self->stopping && self->end_timer <= END_TIMER_MAX) {
		gfloat t;

		if (self->timer > 0.0f)
			self->timer = MAX(self->timer - increment, 0.0f);
		self->begin_timer = 0.0f;
		self->end_timer += delta;
		/* InterpolateEndTransition: back to rest from where the eye is */
		t = MIN(self->end_timer / END_TIMER_MAX, 1.0f);
		position[0] = self->offset[0] * (1.0f - t);
		position[1] = self->offset[1] * (1.0f - t);
		plot_rotation(self, rotation);
	} else if (self->stopping) {
		self->end_timer = 0.0f;
		self->timer = (gfloat)G_PI;
		self->stopping = FALSE;
	}
	if (self->timer > 2.0f * (gfloat)G_PI)
		self->timer = 0.0f;

	apply_bounce(self, grounded, swimming, delta, position);
	memcpy(self->offset, position, sizeof(self->offset));
	memcpy(self->nod, rotation, sizeof(self->nod));
}

void
lf_head_bobber_get_offset(
	LfHeadBobber *self,
	gfloat       *offset
){
	g_return_if_fail(LF_IS_HEAD_BOBBER(self));
	g_return_if_fail(offset != NULL);

	memcpy(offset, self->offset, sizeof(self->offset));
}

void
lf_head_bobber_get_nod(
	LfHeadBobber *self,
	gfloat       *nod
){
	g_return_if_fail(LF_IS_HEAD_BOBBER(self));
	g_return_if_fail(nod != NULL);

	memcpy(nod, self->nod, sizeof(self->nod));
}

LfBobStyle
lf_head_bobber_get_style(LfHeadBobber *self)
{
	g_return_val_if_fail(LF_IS_HEAD_BOBBER(self), LF_BOB_STYLE_WALKING);

	return self->style;
}
