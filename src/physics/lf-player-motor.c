/*
 * lf-player-motor.c - the player's body: walk, run, sneak, crouch, jump, fall
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * U2.3.  Ports the movement rules of Daggerfall Unity's PlayerMotor,
 * AcrobatMotor, FrictionMotor, PlayerSpeedChanger, PlayerHeightChanger
 * and PlayerGroundMotor (Daggerfall Unity, Copyright (c) Daggerfall
 * Workshop, MIT License; see docs/licenses.org).  DFU's Unity units are
 * engine units (both are Daggerfall units / 40), so its constants carry
 * over unchanged.  Unity's CharacterController is replaced by
 * lf_collision_world_move_capsule() (libregnum's LrgCharacterController).
 *
 * One step (DFU's FixedUpdate):
 *
 *  1. height: crouch at once, stand up only with head room
 *     (PlayerHeightChanger.CanStand), the capsule height eases over
 *     0.1 s (timerFast);
 *  2. speed: walk/crouch base speed from the Speed attribute, run or
 *     sneak decided while grounded (PlayerSpeedChanger);
 *  3. moving platform: follow the object stood on (PlayerGroundMotor);
 *  4. grounded: input sets the horizontal velocity, a jump sets the
 *     vertical one (AcrobatMotor.HandleJumpInput); airborne: the
 *     velocity is kept (no air control, as DFU's default), the fall
 *     start is remembered (CheckInitFall);
 *  5. gravity (ApplyGravity), the capsule move, head hits reflect the
 *     upward speed (HitHead);
 *  6. landing: fall distance and the classic damage (PlayerHealth:
 *     5 HP per unit beyond 5) go to the player-landed hook.
 *
 * M5 (U5.2b block): the player's magic effects change the step through
 * the constant flags of the bound effect manager (lf_player_motor_bind_
 * effects()): paralysis, levitation (DFU LevitateMotor), slow falling and
 * the Jumping spell (DFU AcrobatMotor).  See docs/physics/player-motor.org.
 */

#include "librefall.h"
#include "physics/lf-physics-private.h"
#include "magic/effects/lf-effects-b-private.h"

#include <math.h>
#include <string.h>

/* PlayerSpeedChanger: classic speed units per engine unit per second */
#define SPEED_UNIT_RATIO      (39.5f)
/* PlayerSpeedChanger.dfWalkBase / dfCrouchBase */
#define WALK_BASE             (150.0f)
#define CROUCH_BASE           (50.0f)
/*
 * Running skill until M3 entities provide it: run speed is
 * base * (1.35 + running / 200), i.e. 1.6 x the base at 50.
 */
#define DEFAULT_RUNNING_SKILL (50)
/* FrictionMotor: diagonal input is scaled to keep the speed */
#define DIAGONAL_FACTOR       (0.7071f)
/* AcrobatMotor: a jump needs this long on the ground first */
#define JUMP_MIN_GROUNDED     (0.1f)
/* AcrobatMotor.crouchingJumpDelta */
#define CROUCH_JUMP_FACTOR    (0.8f)
/* AcrobatMotor: forward push of a moving jump, fraction of jump speed */
#define JUMP_FORWARD_PUSH     (0.05f)
/* PlayerHealth.ApplyPlayerFallDamage: HP per unit beyond the threshold */
#define FALL_DAMAGE_PER_UNIT  (5.0f)
/* PlayerHeightChanger.timerFast: crouch/stand transition seconds */
#define HEIGHT_CHANGE_TIME    (0.1f)
/* Longest step simulated in one go (the session clamps too) */
#define MAX_DELTA             (0.25f)

/*
 * M5 (U5.2b) magic movement, from Daggerfall Unity's LevitateMotor and
 * AcrobatMotor:
 *
 * LevitateMotor.standardLevitateMoveSpeed: units per second while
 * levitating (any direction, no gravity).
 */
#define LEVITATE_SPEED        (4.0f)
/*
 * AcrobatMotor.slowFallSpeed is 105 x Time.deltaTime per frame added to
 * a move that is itself scaled by Time.deltaTime, i.e. frame-rate
 * dependent; at DFU's 60 Hz reference that is 105 / 60 = 1.75 units per
 * second of constant descent, which librefall uses at any tick rate.
 */
#define SLOW_FALL_SPEED       (105.0f / 60.0f)
/* AcrobatMotor.jumpSpellMultiplier: the Jumping spell adds +60 % */
#define JUMP_SPELL_MULTIPLIER (0.6f)

struct _LfPlayerMotor {
	GObject           parent_instance;

	LfConfig         *config;          /* owned */
	LfHookBus        *hooks;           /* owned, nullable */
	LfCollisionWorld *collision;       /* owned, nullable */

	gfloat            feet[3];
	gfloat            velocity[3];     /* actual displacement per second */
	gfloat            move[3];         /* intended velocity (DFU moveDirection) */
	gfloat            height;          /* current capsule height */
	gboolean          crouched;
	gboolean          grounded;
	gfloat            grounded_time;
	gboolean          jumping;
	gboolean          falling;
	gfloat            fall_start;
	gfloat            last_fall;
	gboolean          running;
	gboolean          sneaking;
	gboolean          moving;
	gfloat            plane_y;         /* ground without a collision world */
	guint64           platform_id;
	gfloat            platform_local[3];
	LfMotorState      state;
	gint              speed_attribute;
	gboolean          noclip;

	/* M5 (U5.2b): the player's effects (weak), read every step */
	LfEffectManager  *effects;
};

G_DEFINE_FINAL_TYPE(LfPlayerMotor, lf_player_motor, G_TYPE_OBJECT)

static void
lf_player_motor_dispose(GObject *object)
{
	LfPlayerMotor *self;

	self = LF_PLAYER_MOTOR(object);
	g_clear_weak_pointer(&self->effects);
	g_clear_object(&self->collision);
	g_clear_object(&self->hooks);
	g_clear_object(&self->config);

	G_OBJECT_CLASS(lf_player_motor_parent_class)->dispose(object);
}

static void
lf_player_motor_class_init(LfPlayerMotorClass *klass)
{
	G_OBJECT_CLASS(klass)->dispose = lf_player_motor_dispose;
}

static void
lf_player_motor_init(LfPlayerMotor *self)
{
	self->speed_attribute = LF_PLAYER_MOTOR_DEFAULT_SPEED_ATTRIBUTE;
	self->height = LF_PLAYER_MOTOR_STANDING_HEIGHT;
	self->grounded = TRUE;
	self->state = LF_MOTOR_STATE_IDLE;
}

LfPlayerMotor *
lf_player_motor_new(
	LfConfig  *config,
	LfHookBus *hooks
){
	LfPlayerMotor *self;

	g_return_val_if_fail(LF_IS_CONFIG(config), NULL);
	g_return_val_if_fail(hooks == NULL || LF_IS_HOOK_BUS(hooks), NULL);

	self = (LfPlayerMotor *)g_object_new(LF_TYPE_PLAYER_MOTOR, NULL);
	self->config = (LfConfig *)g_object_ref(config);
	self->hooks = hooks != NULL ? (LfHookBus *)g_object_ref(hooks) : NULL;
	g_object_get(config, "debug-noclip", &self->noclip, NULL);
	if (self->noclip)
		self->state = LF_MOTOR_STATE_NOCLIP;
	return self;
}

void
lf_player_motor_set_collision_world(
	LfPlayerMotor    *self,
	LfCollisionWorld *world
){
	g_return_if_fail(LF_IS_PLAYER_MOTOR(self));
	g_return_if_fail(world == NULL || LF_IS_COLLISION_WORLD(world));

	g_set_object(&self->collision, world);
	self->platform_id = LF_SCENE_OBJECT_LOAD_ID_NONE;
}

LfCollisionWorld *
lf_player_motor_get_collision_world(LfPlayerMotor *self)
{
	g_return_val_if_fail(LF_IS_PLAYER_MOTOR(self), NULL);

	return self->collision;
}

/* --- speeds (PlayerSpeedChanger) --- */

/* GetWalkSpeed(): (speed + 150 - drag) / 39.5, drag = (100 - max (speed, 30)) / 2 */
static gfloat
walk_speed(gint speed)
{
	gfloat drag;

	drag = 0.5f * (100.0f - (gfloat)MAX(speed, 30));
	return ((gfloat)speed + WALK_BASE - drag) / SPEED_UNIT_RATIO;
}

/* GetRunSpeed() on foot, standing */
static gfloat
run_speed(gint speed)
{
	gfloat base;

	base = ((gfloat)speed + WALK_BASE) / SPEED_UNIT_RATIO;
	return base * (1.35f + (gfloat)DEFAULT_RUNNING_SKILL / 200.0f);
}

/* GetBaseSpeed() while crouched */
static gfloat
crouch_speed(gint speed)
{
	return ((gfloat)speed + CROUCH_BASE) / SPEED_UNIT_RATIO;
}

/* ApplyInputSpeedAdjustment() while sneaking */
static gfloat
sneak_speed(gfloat base)
{
	return base / 2.0f - 1.0f / SPEED_UNIT_RATIO;
}

gfloat
lf_player_motor_get_speed(
	LfPlayerMotor *self,
	LfMotorState   state
){
	g_return_val_if_fail(LF_IS_PLAYER_MOTOR(self), 0.0f);

	switch (state) {
	case LF_MOTOR_STATE_WALK:
		return walk_speed(self->speed_attribute);
	case LF_MOTOR_STATE_RUN:
		return run_speed(self->speed_attribute);
	case LF_MOTOR_STATE_SNEAK:
		return sneak_speed(walk_speed(self->speed_attribute));
	case LF_MOTOR_STATE_CROUCH:
		return crouch_speed(self->speed_attribute);
	case LF_MOTOR_STATE_IDLE:
	case LF_MOTOR_STATE_JUMP:
	case LF_MOTOR_STATE_FALL:
	case LF_MOTOR_STATE_NOCLIP:
	default:
		return 0.0f;
	}
}

/* --- helpers --- */

static void
emit_landed(
	LfPlayerMotor *self,
	gfloat         fall_distance
){
	g_autoptr(LfHookEvent) event = NULL;
	gint damage;

	/* PlayerHealth.ApplyPlayerFallDamage; applied by entities in M3 */
	damage = 0;
	if (fall_distance > LF_PLAYER_MOTOR_FALL_DAMAGE_THRESHOLD)
		damage = (gint)(FALL_DAMAGE_PER_UNIT * (fall_distance - LF_PLAYER_MOTOR_FALL_DAMAGE_THRESHOLD));

	if (self->hooks == NULL)
		return;
	event = lf_hook_event_new(LF_HOOK_PLAYER_LANDED);
	lf_hook_event_set_double(event, "fall-distance", (gdouble)fall_distance);
	lf_hook_event_set_int(event, "damage", damage);
	lf_hook_event_set_double(event, "x", (gdouble)self->feet[0]);
	lf_hook_event_set_double(event, "y", (gdouble)self->feet[1]);
	lf_hook_event_set_double(event, "z", (gdouble)self->feet[2]);
	lf_hook_bus_emit(self->hooks, event);
}

/* forward (yaw 0 = +Z, 90 = +X) and right, as LfCameraRig */
static void
heading_vectors(
	gfloat  yaw,
	gfloat *forward,
	gfloat *right
){
	gfloat rad;

	rad = yaw * (gfloat)G_PI / 180.0f;
	forward[0] = sinf(rad);
	forward[1] = 0.0f;
	forward[2] = cosf(rad);
	right[0] = -cosf(rad);
	right[1] = 0.0f;
	right[2] = sinf(rad);
}

/* PlayerHeightChanger: crouch at once, stand when there is room */
static void
update_height(
	LfPlayerMotor      *self,
	const LfMotorInput *input,
	gfloat              delta
){
	gfloat target;
	gfloat rate;

	if (input->crouch) {
		self->crouched = TRUE;
	} else if (self->crouched) {
		if (self->collision == NULL ||
		    lf_collision_world_can_stand(self->collision, self->feet, LF_PLAYER_MOTOR_RADIUS,
		                                 LF_PLAYER_MOTOR_STANDING_HEIGHT))
			self->crouched = FALSE;
	}

	target = self->crouched ? LF_PLAYER_MOTOR_CROUCH_HEIGHT : LF_PLAYER_MOTOR_STANDING_HEIGHT;
	rate = (LF_PLAYER_MOTOR_STANDING_HEIGHT - LF_PLAYER_MOTOR_CROUCH_HEIGHT) / HEIGHT_CHANGE_TIME;
	if (self->height < target)
		self->height = MIN(target, self->height + rate * delta);
	else if (self->height > target)
		self->height = MAX(target, self->height - rate * delta);
}

/* PlayerGroundMotor.MoveWithMovingPlatform: follow the object stood on */
static void
follow_platform(LfPlayerMotor *self)
{
	LfTransform transform;
	LfCollisionMove move;
	gfloat target[3];
	gfloat motion[3];

	if (self->collision == NULL || self->platform_id == LF_SCENE_OBJECT_LOAD_ID_NONE)
		return;
	if (!lf_collision_world_get_object_transform(self->collision, self->platform_id, &transform)) {
		self->platform_id = LF_SCENE_OBJECT_LOAD_ID_NONE;
		return;
	}

	lf_transform_apply(&transform, self->platform_local, target);
	motion[0] = target[0] - self->feet[0];
	motion[1] = target[1] - self->feet[1];
	motion[2] = target[2] - self->feet[2];
	if (motion[0] == 0.0f && motion[1] == 0.0f && motion[2] == 0.0f)
		return;

	lf_collision_world_move_capsule_snap(self->collision, self->feet, LF_PLAYER_MOTOR_RADIUS,
	                                     self->height, motion, 0.0f, LF_PLAYER_MOTOR_MAX_SLOPE,
	                                     FALSE, &move);
	memcpy(self->feet, move.position, sizeof(self->feet));
}

static void
remember_platform(
	LfPlayerMotor *self,
	guint64        load_id
){
	LfTransform transform;
	LfTransform inverse;

	self->platform_id = LF_SCENE_OBJECT_LOAD_ID_NONE;
	if (self->collision == NULL || load_id == LF_SCENE_OBJECT_LOAD_ID_NONE)
		return;
	if (!lf_collision_world_get_object_transform(self->collision, load_id, &transform) ||
	    !lf_physics_transform_inverse(&transform, &inverse))
		return;
	lf_transform_apply(&inverse, self->feet, self->platform_local);
	self->platform_id = load_id;
}

static void
step_noclip(
	LfPlayerMotor      *self,
	const LfMotorInput *input,
	gfloat              delta
){
	gfloat forward[3];
	gfloat right[3];
	gfloat dir[3];
	gfloat len;
	gfloat speed;
	guint k;

	heading_vectors(input->yaw, forward, right);
	for (k = 0; k < 3; k++)
		dir[k] = forward[k] * input->forward + right[k] * input->right;
	dir[1] += input->up;
	len = sqrtf(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]);
	if (len > 1.0f) {
		for (k = 0; k < 3; k++)
			dir[k] /= len;
	}

	speed = input->run ? run_speed(self->speed_attribute) : walk_speed(self->speed_attribute);
	for (k = 0; k < 3; k++) {
		self->velocity[k] = dir[k] * speed;
		self->feet[k] += self->velocity[k] * delta;
	}
	memset(self->move, 0, sizeof(self->move));
	self->grounded = FALSE;
	self->grounded_time = 0.0f;
	self->falling = FALSE;
	self->jumping = FALSE;
	self->platform_id = LF_SCENE_OBJECT_LOAD_ID_NONE;
	self->plane_y = self->feet[1];
	self->moving = len > 0.0f;
	self->state = LF_MOTOR_STATE_NOCLIP;
}

/* the motion without a collision world: a flat plane at plane_y */
static void
move_on_plane(
	LfPlayerMotor   *self,
	const gfloat    *motion,
	LfCollisionMove *out
){
	memset(out, 0, sizeof(*out));
	out->position[0] = self->feet[0] + motion[0];
	out->position[1] = self->feet[1] + motion[1];
	out->position[2] = self->feet[2] + motion[2];
	out->ground_normal[1] = 1.0f;
	if (out->position[1] <= self->plane_y) {
		out->position[1] = self->plane_y;
		out->grounded = TRUE;
	}
}

/*
 * step_levitate:
 * M5 (U5.2b), Daggerfall Unity's LevitateMotor: while the Levitate
 * effect runs the player flies at LEVITATE_SPEED along the heading,
 * strafes, and rises or sinks with the up intent (jump / crouch), with
 * no gravity but with collision (walls and floors still block).  The
 * fall start follows the body, so a fall begins where levitation ends.
 */
static void
step_levitate(
	LfPlayerMotor      *self,
	const LfMotorInput *input,
	gfloat              delta
){
	LfCollisionMove move;
	gfloat forward[3];
	gfloat right[3];
	gfloat start[3];
	gfloat motion[3];
	gfloat factor;
	guint k;

	memcpy(start, self->feet, sizeof(start));
	heading_vectors(input->yaw, forward, right);
	factor = (input->forward != 0.0f && input->right != 0.0f) ? DIAGONAL_FACTOR : 1.0f;
	for (k = 0; k < 3; k++)
		motion[k] = (forward[k] * input->forward + right[k] * input->right) * factor *
		            LEVITATE_SPEED * delta;
	motion[1] += input->up * LEVITATE_SPEED * delta;

	if (self->collision != NULL)
		lf_collision_world_move_capsule_snap(self->collision, self->feet, LF_PLAYER_MOTOR_RADIUS,
		                                     self->height, motion, 0.0f,
		                                     LF_PLAYER_MOTOR_MAX_SLOPE, FALSE, &move);
	else
		move_on_plane(self, motion, &move);
	memcpy(self->feet, move.position, sizeof(self->feet));

	for (k = 0; k < 3; k++)
		self->velocity[k] = (self->feet[k] - start[k]) / delta;
	memset(self->move, 0, sizeof(self->move));
	self->moving = input->forward != 0.0f || input->right != 0.0f || input->up != 0.0f;
	self->grounded = FALSE;
	self->grounded_time = 0.0f;
	self->falling = FALSE;
	self->jumping = FALSE;
	self->fall_start = self->feet[1];
	self->platform_id = LF_SCENE_OBJECT_LOAD_ID_NONE;
	self->state = LF_MOTOR_STATE_FALL;
}

static LfMotorState
derive_state(LfPlayerMotor *self)
{
	if (!self->grounded)
		return self->jumping && self->move[1] > 0.0f ? LF_MOTOR_STATE_JUMP : LF_MOTOR_STATE_FALL;
	if (self->crouched)
		return LF_MOTOR_STATE_CROUCH;
	if (!self->moving)
		return LF_MOTOR_STATE_IDLE;
	if (self->running)
		return LF_MOTOR_STATE_RUN;
	if (self->sneaking)
		return LF_MOTOR_STATE_SNEAK;
	return LF_MOTOR_STATE_WALK;
}

void
lf_player_motor_step(
	LfPlayerMotor      *self,
	const LfMotorInput *input,
	gfloat              delta
){
	LfMotorInput in;
	LfCollisionMove move;
	gfloat start[3];
	gfloat motion[3];
	gfloat speed;
	gboolean was_grounded;
	gboolean jumped;
	guint magic;
	guint k;

	g_return_if_fail(LF_IS_PLAYER_MOTOR(self));
	g_return_if_fail(input != NULL);

	if (!isfinite(delta) || delta <= 0.0f)
		return;
	delta = MIN(delta, MAX_DELTA);

	/* sanitise the intent */
	in = *input;
	in.forward = isfinite(in.forward) ? CLAMP(in.forward, -1.0f, 1.0f) : 0.0f;
	in.right = isfinite(in.right) ? CLAMP(in.right, -1.0f, 1.0f) : 0.0f;
	in.up = isfinite(in.up) ? CLAMP(in.up, -1.0f, 1.0f) : 0.0f;
	in.yaw = isfinite(in.yaw) ? in.yaw : 0.0f;

	if (self->noclip) {
		step_noclip(self, &in, delta);
		return;
	}

	/*
	 * M5 (U5.2b): the constant flags of the player's effects.  A
	 * paralysed player gets no input (DFU FrictionMotor and
	 * AcrobatMotor ignore it) but still falls; a levitating one flies.
	 */
	magic = self->effects != NULL ? lf_effect_manager_get_flags(self->effects) : 0;
	if ((magic & LF_ENTITY_EFFECT_FLAGS_PARALYZED) != 0) {
		in.forward = 0.0f;
		in.right = 0.0f;
		in.up = 0.0f;
		in.jump = FALSE;
	}
	if ((magic & LF_ENTITY_EFFECT_FLAGS_LEVITATING) != 0) {
		step_levitate(self, &in, delta);
		return;
	}

	memcpy(start, self->feet, sizeof(start));
	was_grounded = self->grounded;
	jumped = FALSE;

	/* 1. crouching and standing */
	update_height(self, &in, delta);

	/* 2. speed; run/sneak are decided on the ground only */
	if (self->grounded) {
		self->running = in.run && !in.sneak && !self->crouched;
		self->sneaking = !self->running && in.sneak;
	}
	speed = self->crouched ? crouch_speed(self->speed_attribute) : walk_speed(self->speed_attribute);
	if (self->running)
		speed = run_speed(self->speed_attribute);
	else if (self->sneaking)
		speed = sneak_speed(speed);

	/* 3. ride whatever we stand on */
	follow_platform(self);

	/* 4. ground or air */
	if (self->grounded) {
		gfloat forward[3];
		gfloat right[3];
		gfloat factor;

		self->jumping = FALSE;
		factor = (in.forward != 0.0f && in.right != 0.0f) ? DIAGONAL_FACTOR : 1.0f;
		heading_vectors(in.yaw, forward, right);
		self->move[0] = (forward[0] * in.forward + right[0] * in.right) * factor * speed;
		self->move[1] = 0.0f;
		self->move[2] = (forward[2] * in.forward + right[2] * in.right) * factor * speed;
		self->moving = in.forward != 0.0f || in.right != 0.0f;

		/* M5 (U5.2b): no jumping while slow falling (DFU HandleJumpInput) */
		if (in.jump && self->grounded_time >= JUMP_MIN_GROUNDED &&
		    (magic & LF_ENTITY_EFFECT_FLAGS_SLOW_FALLING) == 0) {
			self->move[1] = LF_PLAYER_MOTOR_JUMP_SPEED;
			/* M5 (U5.2b): the Jumping spell's +60 % */
			if ((magic & LF_ENTITY_EFFECT_FLAGS_ENHANCED_JUMPING) != 0)
				self->move[1] *= 1.0f + JUMP_SPELL_MULTIPLIER;
			if (self->moving) {
				self->move[0] += forward[0] * LF_PLAYER_MOTOR_JUMP_SPEED * JUMP_FORWARD_PUSH;
				self->move[2] += forward[2] * LF_PLAYER_MOTOR_JUMP_SPEED * JUMP_FORWARD_PUSH;
			}
			if (self->crouched)
				self->move[1] *= CROUCH_JUMP_FACTOR;
			self->jumping = TRUE;
			jumped = TRUE;
		}
	} else if (!self->falling) {
		/* AcrobatMotor.CheckInitFall */
		self->falling = TRUE;
		self->fall_start = self->feet[1];
		if (!self->jumping)
			self->move[1] = 0.0f;
	}

	/* M5 (U5.2b): the Jumping spell gives air control (DFU CheckAirControl) */
	if (!self->grounded && (magic & LF_ENTITY_EFFECT_FLAGS_ENHANCED_JUMPING) != 0) {
		gfloat forward[3];
		gfloat right[3];
		gfloat factor;

		factor = (in.forward != 0.0f && in.right != 0.0f) ? DIAGONAL_FACTOR : 1.0f;
		heading_vectors(in.yaw, forward, right);
		self->move[0] = (forward[0] * in.forward + right[0] * in.right) * factor * speed;
		self->move[2] = (forward[2] * in.forward + right[2] * in.right) * factor * speed;
	}

	/*
	 * 5. gravity and the move; M5 (U5.2b): slow falling descends at a
	 * constant speed and restarts the fall every step, so a fall only
	 * counts from where the effect ran out (DFU ApplyGravity)
	 */
	if (self->falling && (magic & LF_ENTITY_EFFECT_FLAGS_SLOW_FALLING) != 0) {
		self->fall_start = self->feet[1];
		self->move[1] = -SLOW_FALL_SPEED;
	} else {
		self->move[1] -= LF_PLAYER_MOTOR_GRAVITY * delta;
	}
	for (k = 0; k < 3; k++)
		motion[k] = self->move[k] * delta;

	if (self->collision != NULL)
		lf_collision_world_move_capsule_snap(self->collision, self->feet, LF_PLAYER_MOTOR_RADIUS,
		                                     self->height, motion, LF_PLAYER_MOTOR_STEP_HEIGHT,
		                                     LF_PLAYER_MOTOR_MAX_SLOPE,
		                                     was_grounded && !jumped, &move);
	else
		move_on_plane(self, motion, &move);

	memcpy(self->feet, move.position, sizeof(self->feet));

	/* AcrobatMotor.HitHead */
	if (move.hit_ceiling && self->move[1] > 0.0f)
		self->move[1] = -self->move[1];

	/* airborne against a wall: keep only the speed that got through */
	if (!move.grounded && move.hit_wall) {
		self->move[0] = (self->feet[0] - start[0]) / delta;
		self->move[2] = (self->feet[2] - start[2]) / delta;
	}

	for (k = 0; k < 3; k++)
		self->velocity[k] = (self->feet[k] - start[k]) / delta;

	/* 6. landing */
	self->grounded = move.grounded && !(jumped && self->move[1] > 0.0f);
	if (self->grounded) {
		if (self->falling) {
			self->falling = FALSE;
			self->last_fall = MAX(0.0f, self->fall_start - self->feet[1]);
			emit_landed(self, self->last_fall);
		}
		self->jumping = FALSE;
		self->move[1] = 0.0f;
		self->grounded_time += delta;
		remember_platform(self, move.ground_load_id);
	} else {
		self->grounded_time = 0.0f;
		self->platform_id = LF_SCENE_OBJECT_LOAD_ID_NONE;
	}

	self->state = derive_state(self);
}

/* --- position --- */

void
lf_player_motor_set_position(
	LfPlayerMotor *self,
	const gfloat  *feet
){
	g_return_if_fail(LF_IS_PLAYER_MOTOR(self));
	g_return_if_fail(feet != NULL);

	if (!isfinite(feet[0]) || !isfinite(feet[1]) || !isfinite(feet[2]))
		return;

	/*
	 * A teleport clears the vertical speed and any fall in progress
	 * (AcrobatMotor.ClearFallingDamage).  The body counts as standing:
	 * the next step snaps it to ground within a step below, or starts
	 * a fall from here when there is none.
	 */
	memcpy(self->feet, feet, sizeof(self->feet));
	memset(self->move, 0, sizeof(self->move));
	memset(self->velocity, 0, sizeof(self->velocity));
	self->falling = FALSE;
	self->jumping = FALSE;
	self->grounded = TRUE;
	self->grounded_time = 0.0f;
	self->last_fall = 0.0f;
	self->plane_y = feet[1];
	self->platform_id = LF_SCENE_OBJECT_LOAD_ID_NONE;
	self->state = self->noclip ? LF_MOTOR_STATE_NOCLIP : LF_MOTOR_STATE_IDLE;
}

void
lf_player_motor_get_position(
	LfPlayerMotor *self,
	gfloat        *feet
){
	g_return_if_fail(LF_IS_PLAYER_MOTOR(self));
	g_return_if_fail(feet != NULL);

	memcpy(feet, self->feet, sizeof(self->feet));
}

/* the eye sits LF_PLAYER_MOTOR_EYE_OFFSET below the current capsule top */
void
lf_player_motor_get_eye_position(
	LfPlayerMotor *self,
	gfloat        *eye
){
	g_return_if_fail(LF_IS_PLAYER_MOTOR(self));
	g_return_if_fail(eye != NULL);

	eye[0] = self->feet[0];
	eye[1] = self->feet[1] + self->height - LF_PLAYER_MOTOR_EYE_OFFSET;
	eye[2] = self->feet[2];
}

/* floating origin: everything remembered in world space moves along */
void
lf_player_motor_translate(
	LfPlayerMotor *self,
	const gfloat  *offset
){
	g_return_if_fail(LF_IS_PLAYER_MOTOR(self));
	g_return_if_fail(offset != NULL);

	if (!isfinite(offset[0]) || !isfinite(offset[1]) || !isfinite(offset[2]))
		return;
	self->feet[0] += offset[0];
	self->feet[1] += offset[1];
	self->feet[2] += offset[2];
	self->fall_start += offset[1];     /* AcrobatMotor.AdjustFallStart */
	self->plane_y += offset[1];
}

gfloat
lf_player_motor_get_height(LfPlayerMotor *self)
{
	g_return_val_if_fail(LF_IS_PLAYER_MOTOR(self), LF_PLAYER_MOTOR_STANDING_HEIGHT);

	return self->height;
}

LfMotorState
lf_player_motor_get_state(LfPlayerMotor *self)
{
	g_return_val_if_fail(LF_IS_PLAYER_MOTOR(self), LF_MOTOR_STATE_IDLE);

	return self->state;
}

gboolean
lf_player_motor_is_grounded(LfPlayerMotor *self)
{
	g_return_val_if_fail(LF_IS_PLAYER_MOTOR(self), FALSE);

	return self->grounded && !self->noclip;
}

void
lf_player_motor_get_velocity(
	LfPlayerMotor *self,
	gfloat        *velocity
){
	g_return_if_fail(LF_IS_PLAYER_MOTOR(self));
	g_return_if_fail(velocity != NULL);

	memcpy(velocity, self->velocity, sizeof(self->velocity));
}

void
lf_player_motor_set_speed_attribute(
	LfPlayerMotor *self,
	gint           speed
){
	g_return_if_fail(LF_IS_PLAYER_MOTOR(self));

	self->speed_attribute = CLAMP(speed, 1, 100);
}

gint
lf_player_motor_get_speed_attribute(LfPlayerMotor *self)
{
	g_return_val_if_fail(LF_IS_PLAYER_MOTOR(self), LF_PLAYER_MOTOR_DEFAULT_SPEED_ATTRIBUTE);

	return self->speed_attribute;
}

void
lf_player_motor_set_noclip(
	LfPlayerMotor *self,
	gboolean       noclip
){
	g_return_if_fail(LF_IS_PLAYER_MOTOR(self));

	noclip = noclip != FALSE;
	if (noclip == self->noclip)
		return;
	self->noclip = noclip;
	if (noclip) {
		self->state = LF_MOTOR_STATE_NOCLIP;
	} else {
		/* leaving noclip in mid air starts a fall from here */
		self->grounded = FALSE;
		self->falling = FALSE;
		self->jumping = FALSE;
		memset(self->move, 0, sizeof(self->move));
		self->state = LF_MOTOR_STATE_FALL;
	}
}

gboolean
lf_player_motor_get_noclip(LfPlayerMotor *self)
{
	g_return_val_if_fail(LF_IS_PLAYER_MOTOR(self), FALSE);

	return self->noclip;
}

gfloat
lf_player_motor_get_last_fall_distance(LfPlayerMotor *self)
{
	g_return_val_if_fail(LF_IS_PLAYER_MOTOR(self), 0.0f);

	return self->last_fall;
}

/* --- M5 (U5.2b): the player's effects --- */

/*
 * lf_player_motor_bind_effects:
 * The effects that change movement (Levitate, Slowfall, Jumping, Water
 * Walking, Paralyze, Climbing) bind their player's manager here when
 * they start; the motor keeps a weak pointer and reads the manager's
 * constant flags every step (they drop when the effects end).
 */
void
lf_player_motor_bind_effects(
	LfPlayerMotor   *motor,
	LfEffectManager *manager
){
	g_return_if_fail(LF_IS_PLAYER_MOTOR(motor));
	g_return_if_fail(manager == NULL || LF_IS_EFFECT_MANAGER(manager));

	g_set_weak_pointer(&motor->effects, manager);
}

LfEffectManager *
lf_player_motor_get_bound_effects(LfPlayerMotor *motor)
{
	g_return_val_if_fail(LF_IS_PLAYER_MOTOR(motor), NULL);

	return motor->effects;
}
