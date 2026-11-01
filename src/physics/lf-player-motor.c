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
 *
 * Movement lane: PlayerMotor.FixedUpdate's other motors run between
 * steps 3 and 4 as in DFU: RappelMotor, ClimbingMotor and HangingMotor
 * (lf-motor-climb.c), and the water tests of PlayerEnterExit with
 * LevitateMotor's swimming (lf-motor-swim.c).  A climbing, hanging,
 * swimming or rappelling body skips the ground and air steps.  Jumps
 * use the Jumping skill and Athleticism (AcrobatMotor.HandleJumpInput),
 * levitation flies along the look pitch, and the state of every mode
 * saves and restores (lf_player_motor_save_state()).  See
 * docs/physics/movement.org.
 */

#include "librefall.h"
#include "physics/lf-physics-private.h"
#include "physics/lf-player-motor-private.h"
#include "magic/effects/lf-effects-b-private.h"

#include <math.h>
#include <string.h>

/* PlayerSpeedChanger: classic speed units per engine unit per second */
#define SPEED_UNIT_RATIO      (39.5f)
/* PlayerSpeedChanger.dfWalkBase / dfCrouchBase */
#define WALK_BASE             (150.0f)
#define CROUCH_BASE           (50.0f)
/* FrictionMotor: diagonal input is scaled to keep the speed */
#define DIAGONAL_FACTOR       (0.7071f)
/* M24: a fall that moved the body down less than WEDGED_SHARE of the
 * motion asked is held: the body stands (wedged) */
#define WEDGED_SHARE          (0.1f)
/* M24: the fastest a body falls (metres a second) */
#define TERMINAL_SPEED        (50.0f)
/* AcrobatMotor: a jump needs this long on the ground first */
#define JUMP_MIN_GROUNDED     (0.1f)
/* AcrobatMotor.crouchingJumpDelta */
#define CROUCH_JUMP_FACTOR    (0.8f)
/* AcrobatMotor: forward push of a moving jump, fraction of jump speed */
#define JUMP_FORWARD_PUSH     (0.05f)
/* AcrobatMotor.playerJumpSkillMultiplier: Jumping adds up to +50 % */
#define JUMP_SKILL_MULTIPLIER (0.5f)
/* AcrobatMotor.athleticismMultiplier / improvedAthleticismMultiplier */
#define ATHLETICISM_JUMP      (0.1f)
#define IMPROVED_ATHL_JUMP    (0.1f)
/* PlayerHealth.ApplyPlayerFallDamage: HP per unit beyond the threshold */
#define FALL_DAMAGE_PER_UNIT  (5.0f)
/* PlayerHeightChanger timerFast / timerMedium / timerSlow */
#define HEIGHT_TIME_FAST      (0.10f)
#define HEIGHT_TIME_MEDIUM    (0.25f)
#define HEIGHT_TIME_SLOW      (0.40f)
/* Longest step simulated in one go (the session clamps too) */
#define MAX_DELTA             (0.25f)
/* ClimbingMotor.RestoreSaveData: a restored climb holds still 1 s */
#define RESTORE_FREEZE        (1.0f)
/* version of lf_player_motor_save_state() */
#define STATE_VERSION         (2)   /* 2: M10 the "parkour" entry */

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

guint lf_player_motor_signals[LF_MOTOR_N_SIGNALS];

G_DEFINE_FINAL_TYPE(LfPlayerMotor, lf_player_motor, G_TYPE_OBJECT)

static void
lf_player_motor_dispose(GObject *object)
{
	LfPlayerMotor *self;

	self = LF_PLAYER_MOTOR(object);
	g_clear_weak_pointer(&self->effects);
	g_clear_object(&self->water);
	g_clear_object(&self->random);
	g_clear_object(&self->collision);
	g_clear_object(&self->hooks);
	g_clear_object(&self->config);

	G_OBJECT_CLASS(lf_player_motor_parent_class)->dispose(object);
}

static void
lf_player_motor_class_init(LfPlayerMotorClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_player_motor_dispose;

	/**
	 * LfPlayerMotor::footstep:
	 * @motor: the motor
	 * @depth: an #LfWaterDepth: %LF_WATER_DEPTH_NONE for a step on dry
	 *   ground, shallow for wading, swimming or submerged for a stroke
	 * @volume: 1, or 0.5 when moving at less than half speed (sneaking,
	 *   crouching)
	 *
	 * Every %LF_PLAYER_MOTOR_STEP_INTERVAL units walked on the ground
	 * or swum (PlayerFootsteps; never while levitating, climbing or
	 * airborne).
	 */
	lf_player_motor_signals[LF_MOTOR_SIGNAL_FOOTSTEP] =
		g_signal_new("footstep", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0,
		             NULL, NULL, NULL, G_TYPE_NONE, 2, LF_TYPE_WATER_DEPTH, G_TYPE_DOUBLE);

	/**
	 * LfPlayerMotor::splash:
	 * @motor: the motor
	 *
	 * The player started swimming (PlayerEnterExit's PlayLargeSplash).
	 */
	lf_player_motor_signals[LF_MOTOR_SIGNAL_SPLASH] =
		g_signal_new("splash", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0,
		             NULL, NULL, NULL, G_TYPE_NONE, 0);

	/**
	 * LfPlayerMotor::skill-used:
	 * @motor: the motor
	 * @skill: an #LfSkill (%LF_SKILL_CLIMBING for every climbing skill
	 *   check, hanging grip and rappel step)
	 *
	 * The motor used a skill (PlayerEntity.TallySkill); #LfMovement
	 * tallies it on the player.
	 */
	lf_player_motor_signals[LF_MOTOR_SIGNAL_SKILL_USED] =
		g_signal_new("skill-used", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0,
		             NULL, NULL, NULL, G_TYPE_NONE, 1, LF_TYPE_SKILL);

	/**
	 * LfPlayerMotor::mode-changed:
	 * @motor: the motor
	 * @mode: the new #LfMotorMode
	 *
	 * The movement mode changed (the "climbing mode" HUD messages).
	 */
	lf_player_motor_signals[LF_MOTOR_SIGNAL_MODE_CHANGED] =
		g_signal_new("mode-changed", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0,
		             NULL, NULL, NULL, G_TYPE_NONE, 1, LF_TYPE_MOTOR_MODE);

	/**
	 * LfPlayerMotor::parkour-changed:
	 * @motor: the motor
	 * @old_state: the #LfParkourState left
	 * @new_state: the #LfParkourState entered
	 *
	 * M10 (U10.4): the parkour sub-state changed (a mantle started, a
	 * hang was caught, a hold let go).
	 */
	lf_player_motor_signals[LF_MOTOR_SIGNAL_PARKOUR_CHANGED] =
		g_signal_new("parkour-changed", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0,
		             NULL, NULL, NULL, G_TYPE_NONE, 2, LF_TYPE_PARKOUR_STATE, LF_TYPE_PARKOUR_STATE);

	/**
	 * LfPlayerMotor::parkour-fatigue:
	 * @motor: the motor
	 * @amount: Fatigue points spent (a move costs a jump's, a hold a
	 *   climbing minute's loss every second)
	 *
	 * M10 (U10.4): parkour spent Fatigue; #LfMovement takes it from the
	 * player.
	 */
	lf_player_motor_signals[LF_MOTOR_SIGNAL_PARKOUR_FATIGUE] =
		g_signal_new("parkour-fatigue", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0,
		             NULL, NULL, NULL, G_TYPE_NONE, 1, G_TYPE_INT);
}

static void
lf_player_motor_init(LfPlayerMotor *self)
{
	self->speed_attribute = LF_PLAYER_MOTOR_DEFAULT_SPEED_ATTRIBUTE;
	self->height = LF_PLAYER_MOTOR_STANDING_HEIGHT;
	self->grounded = TRUE;
	self->touch_below = TRUE;
	self->state = LF_MOTOR_STATE_IDLE;
	self->mode = LF_MOTOR_MODE_GROUND;
	self->depth = LF_WATER_DEPTH_NONE;
	self->rappel_stage = LF_RAPPEL_INACTIVE;
	lf_motor_abilities_init(&self->abilities);
	self->random = lf_random_new(0);
	/* M10: parkour off, a full grip, Fatigue unknown */
	self->parkour_flags = LF_PARKOUR_NONE;
	self->parkour = LF_PARKOUR_STATE_NONE;
	self->pk_grip = 1.0f;
	self->fatigue = -1;
	self->max_fatigue = 0;
}

/* debug.noclip changed: the motor follows it (lf_player_motor_set_noclip()) */
static void
on_noclip_changed(
	GObject    *config,
	GParamSpec *pspec,
	gpointer    user_data
){
	LfPlayerMotor *self;
	gboolean noclip;

	(void)pspec;
	self = LF_PLAYER_MOTOR(user_data);
	noclip = FALSE;
	g_object_get(config, "debug-noclip", &noclip, NULL);
	lf_player_motor_set_noclip(self, noclip);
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
	if (self->noclip) {
		self->state = LF_MOTOR_STATE_NOCLIP;
		self->mode = LF_MOTOR_MODE_NOCLIP;
	}
	/*
	 * debug.noclip seeds the motor and keeps driving it: an option set
	 * while playing (a script's lf.config_set, the console, the options
	 * window) turns noclip on or off at once.  Connected to the motor, so
	 * the handler goes when the motor does.
	 */
	g_signal_connect_object(config, "notify::debug-noclip", G_CALLBACK(on_noclip_changed), self, 0);
	self->speed = lf_motor_walk_speed(self);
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

/* GetRunSpeed() on foot, standing: base * (1.35 + running / 200) */
static gfloat
run_speed(
	gint speed,
	gint running
){
	gfloat base;

	base = ((gfloat)speed + WALK_BASE) / SPEED_UNIT_RATIO;
	return base * (1.35f + (gfloat)running / 200.0f);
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
lf_motor_walk_speed(LfPlayerMotor *self)
{
	return walk_speed(self->speed_attribute);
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
		return run_speed(self->speed_attribute, self->abilities.running);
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
	LfHookEvent *formula;
	gint damage;

	/* PlayerHealth.ApplyPlayerFallDamage; applied by entities in M3 */
	damage = 0;
	if (fall_distance > LF_PLAYER_MOTOR_FALL_DAMAGE_THRESHOLD)
		damage = (gint)(FALL_DAMAGE_PER_UNIT * (fall_distance - LF_PLAYER_MOTOR_FALL_DAMAGE_THRESHOLD));

	/* U8.7: the fall's damage as mods see it (also for short falls) */
	formula = lf_formula_hooks_begin(LF_HOOK_FORMULA_FALL_DAMAGE);
	if (formula != NULL) {
		lf_hook_event_set_double(formula, "fall-distance", (gdouble)fall_distance);
		damage = lf_formula_hooks_finish_int(formula, damage);
		damage = MAX(0, damage);
	}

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

void
lf_motor_heading_vectors(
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

void
lf_motor_set_mode(
	LfPlayerMotor *self,
	LfMotorMode    mode
){
	if (self->mode == mode)
		return;
	self->mode = mode;
	g_signal_emit(self, lf_player_motor_signals[LF_MOTOR_SIGNAL_MODE_CHANGED], 0, (gint)mode);
}

void
lf_motor_init_fall(LfPlayerMotor *self)
{
	if (self->falling)
		return;
	self->falling = TRUE;
	self->fall_start = self->feet[1];
	if (!self->jumping)
		self->move[1] = 0.0f;
}

void
lf_motor_cancel_movement(LfPlayerMotor *self)
{
	memset(self->move, 0, sizeof(self->move));
	self->platform_id = LF_SCENE_OBJECT_LOAD_ID_NONE;
	/* AcrobatMotor.ClearFallingDamage */
	self->falling = FALSE;
	self->jumping = FALSE;
	self->fall_start = self->feet[1];
}

gboolean
lf_motor_raycast(
	LfPlayerMotor  *self,
	const gfloat   *origin,
	const gfloat   *direction,
	gfloat          distance,
	LfCollisionHit *out_hit
){
	if (self->collision == NULL)
		return FALSE;
	return lf_collision_world_raycast_solid(self->collision, origin, direction, distance, out_hit);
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

void
lf_motor_move(
	LfPlayerMotor   *self,
	const gfloat    *motion,
	gfloat           step_height,
	gboolean         snap,
	LfCollisionMove *out
){
	if (self->collision != NULL)
		lf_collision_world_move_capsule_snap(self->collision, self->feet, LF_PLAYER_MOTOR_RADIUS,
		                                     self->height, motion, step_height,
		                                     LF_PLAYER_MOTOR_MAX_SLOPE, snap, out);
	else
		move_on_plane(self, motion, out);
	/*
	 * M7 acceptance: what the body touched (DaggerfallActionCollision):
	 * the object stood on, and the object a blocked horizontal move ran
	 * into, found by a ray from the waist along the move; the session
	 * turns them into walk-on and walk-into triggers.
	 */
	if (out->grounded && out->ground_load_id != LF_SCENE_OBJECT_LOAD_ID_NONE)
		self->contact_ground = out->ground_load_id;
	if (out->hit_wall && self->collision != NULL) {
		gfloat flat;

		flat = sqrtf(motion[0] * motion[0] + motion[2] * motion[2]);
		if (flat > 1e-5f) {
			LfCollisionHit hit;
			gfloat origin[3];
			gfloat dir[3];

			origin[0] = self->feet[0];
			origin[1] = self->feet[1] + self->height * 0.5f;
			origin[2] = self->feet[2];
			dir[0] = motion[0] / flat;
			dir[1] = 0.0f;
			dir[2] = motion[2] / flat;
			if (lf_collision_world_raycast_solid(self->collision, origin, dir,
			                                     LF_PLAYER_MOTOR_RADIUS + 0.15f + flat, &hit) &&
			    hit.object_load_id != LF_SCENE_OBJECT_LOAD_ID_NONE)
				self->contact_wall = hit.object_load_id;
		}
	}
	memcpy(self->feet, out->position, sizeof(self->feet));
	self->touch_sides = out->hit_wall;
	self->touch_above = out->hit_ceiling;
	self->touch_below = out->grounded;
}

/*
 * update_height:
 * PlayerHeightChanger.DecideHeightAction: on an exterior water tile the
 * body sinks to the swim height (timerSlow); a climber stands; a
 * dungeon swimmer off the ground is crouched (forcedSwimCrouch,
 * timerMedium); otherwise crouch follows the input (a swimmer only
 * while on the bottom), standing up needs head room (CanStand).
 */
static void
update_height(
	LfPlayerMotor      *self,
	const LfMotorInput *input,
	gfloat              delta
){
	gfloat target;
	gfloat time;
	gfloat rate;
	gboolean want_crouch;

	if (self->tile_swimming) {
		self->crouched = FALSE;
		target = LF_PLAYER_MOTOR_SWIM_HEIGHT;
		time = HEIGHT_TIME_SLOW;
	} else {
		time = HEIGHT_TIME_FAST;
		if (lf_motor_parkour_holds(self)) {
			/* M10: a parkour move sets its own stance */
			want_crouch = self->pk_moving && self->pk_crouch;
			time = HEIGHT_TIME_FAST;
		} else if (self->climbing || self->hanging) {
			want_crouch = FALSE;
			time = HEIGHT_TIME_MEDIUM;
		} else if (self->swimming && !self->grounded) {
			want_crouch = TRUE;
			time = HEIGHT_TIME_MEDIUM;
		} else {
			/* M7 parity: a rider cannot crouch (PlayerHeightChanger) */
			want_crouch = input->crouch && self->ride_base <= 0.0f;
		}

		if (want_crouch) {
			self->crouched = TRUE;
		} else if (self->crouched) {
			if (self->collision == NULL ||
			    lf_collision_world_can_stand(self->collision, self->feet, LF_PLAYER_MOTOR_RADIUS,
			                                 LF_PLAYER_MOTOR_STANDING_HEIGHT))
				self->crouched = FALSE;
		}
		target = self->crouched ? LF_PLAYER_MOTOR_CROUCH_HEIGHT : LF_PLAYER_MOTOR_STANDING_HEIGHT;
	}

	/* the classic transitions take a fixed time whatever the distance */
	rate = (LF_PLAYER_MOTOR_STANDING_HEIGHT - LF_PLAYER_MOTOR_CROUCH_HEIGHT) / time;
	if (target < LF_PLAYER_MOTOR_CROUCH_HEIGHT || self->height < LF_PLAYER_MOTOR_CROUCH_HEIGHT)
		rate = (LF_PLAYER_MOTOR_STANDING_HEIGHT - LF_PLAYER_MOTOR_SWIM_HEIGHT) / time;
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

/* leaves every other mode (noclip, levitation take over the body) */
static void
leave_water_and_walls(LfPlayerMotor *self)
{
	lf_motor_climb_reset(self);
	self->swimming = FALSE;
	self->tile_swimming = FALSE;
	self->depth = LF_WATER_DEPTH_NONE;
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

	leave_water_and_walls(self);
	lf_motor_heading_vectors(input->yaw, forward, right);
	for (k = 0; k < 3; k++)
		dir[k] = forward[k] * input->forward + right[k] * input->right;
	dir[1] += input->up;
	len = sqrtf(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]);
	if (len > 1.0f) {
		for (k = 0; k < 3; k++)
			dir[k] /= len;
	}

	speed = input->run ? run_speed(self->speed_attribute, self->abilities.running)
	                   : walk_speed(self->speed_attribute);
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
	lf_motor_set_mode(self, LF_MOTOR_MODE_NOCLIP);
}

/*
 * step_levitate:
 * M5 (U5.2b), Daggerfall Unity's LevitateMotor: while the Levitate
 * effect runs the player flies at LEVITATE_SPEED along the look (the
 * camera's TransformDirection: the input pitch tilts forward flight),
 * strafes, and rises or sinks with the up intent (jump / crouch), with
 * no gravity but with collision (walls and floors still block).  The
 * fall start follows the body, so a fall begins where levitation ends.
 * Levitating lets go of walls and ceilings and never swims.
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
	gfloat cp;
	gfloat sp;
	gfloat up;
	guint k;

	leave_water_and_walls(self);
	memcpy(start, self->feet, sizeof(start));
	lf_motor_heading_vectors(input->yaw, forward, right);
	cp = cosf(input->pitch * (gfloat)G_PI / 180.0f);
	sp = sinf(input->pitch * (gfloat)G_PI / 180.0f);
	forward[0] *= cp;
	forward[2] *= cp;
	forward[1] = sp;
	factor = (input->forward != 0.0f && input->right != 0.0f) ? DIAGONAL_FACTOR : 1.0f;
	for (k = 0; k < 3; k++)
		motion[k] = (forward[k] * input->forward + right[k] * input->right) * factor *
		            LEVITATE_SPEED * delta;

	/* jump / float up rises, crouch / float down sinks */
	up = input->up;
	if (up == 0.0f && input->crouch)
		up = -1.0f;
	motion[1] += up * LEVITATE_SPEED * delta;

	/* PlayerHeightChanger: a levitating player stands */
	self->crouched = FALSE;
	self->height = LF_PLAYER_MOTOR_STANDING_HEIGHT;
	lf_motor_move(self, motion, 0.0f, FALSE, &move);

	for (k = 0; k < 3; k++)
		self->velocity[k] = (self->feet[k] - start[k]) / delta;
	memset(self->move, 0, sizeof(self->move));
	self->moving = input->forward != 0.0f || input->right != 0.0f || up != 0.0f;
	self->grounded = FALSE;
	self->grounded_time = 0.0f;
	self->falling = FALSE;
	self->jumping = FALSE;
	self->fall_start = self->feet[1];
	self->platform_id = LF_SCENE_OBJECT_LOAD_ID_NONE;
	self->state = LF_MOTOR_STATE_FALL;
	lf_motor_set_mode(self, LF_MOTOR_MODE_LEVITATE);
}

static LfMotorState
derive_state(LfPlayerMotor *self)
{
	/* the wall, ceiling and water modes move without walking states */
	if (self->climbing || self->hanging || self->swimming || lf_motor_parkour_holds(self))
		return self->moving ? LF_MOTOR_STATE_WALK : LF_MOTOR_STATE_IDLE;
	if (self->rappel_stage != LF_RAPPEL_INACTIVE)
		return LF_MOTOR_STATE_FALL;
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

/*
 * update_speed:
 * PlayerMotor.UpdateSpeed: the base speed (crouching only slows a
 * player out of water), the run / sneak adjustment, then the swim speed
 * in water without water walking.  Run and sneak are decided while
 * grounded or swimming (CaptureInputSpeedAdjustment).
 */
static void
update_speed(
	LfPlayerMotor      *self,
	const LfMotorInput *input
){
	LfHookEvent *event;
	gboolean in_water;
	gfloat speed;

	in_water = self->swimming || self->tile_swimming;
	if (self->grounded || in_water) {
		self->running = input->run && !input->sneak && (!self->crouched || in_water);
		/* M7 parity: a rider does not sneak (CanRunUnlessRiding) */
		self->sneaking = !self->running && input->sneak && self->ride_base <= 0.0f;
	}
	if (self->crouched && !in_water)
		speed = crouch_speed(self->speed_attribute);
	else
		speed = walk_speed(self->speed_attribute);
	/* M7 parity: GetBaseSpeed() and GetRunSpeed() while riding */
	if (self->ride_base > 0.0f && !in_water) {
		speed = ((gfloat)self->speed_attribute + self->ride_base) / SPEED_UNIT_RATIO;
		if (self->running)
			speed *= 1.35f + (gfloat)self->abilities.running / 200.0f;
	} else if (self->running) {
		speed = run_speed(self->speed_attribute, self->abilities.running);
	} else if (self->sneaking) {
		speed = sneak_speed(speed);
	}
	if (in_water && (self->magic & LF_ENTITY_EFFECT_FLAGS_WATER_WALKING) == 0)
		speed = lf_motor_swim_speed(self, speed);

	/* U8.7: a faster (or slower) walk is a mod's business */
	event = lf_formula_hooks_begin(LF_HOOK_FORMULA_MOVE_SPEED);
	if (event != NULL) {
		lf_hook_event_set_boolean(event, "running", self->running);
		lf_hook_event_set_boolean(event, "sneaking", self->sneaking);
		lf_hook_event_set_boolean(event, "crouched", self->crouched);
		lf_hook_event_set_boolean(event, "swimming", in_water);
		speed = (gfloat)lf_formula_hooks_finish_double(event, (gdouble)speed);
		speed = MAX(0.0f, speed);
	}
	self->speed = speed;
}

/* AcrobatMotor.HandleJumpInput's speed: skill, talents, the spell */
static gfloat
jump_speed(LfPlayerMotor *self)
{
	gfloat multiplier;

	multiplier = 1.0f + (gfloat)self->abilities.jumping * JUMP_SKILL_MULTIPLIER / 100.0f;
	if (self->abilities.athleticism) {
		multiplier += ATHLETICISM_JUMP;
		if (self->abilities.improved_athleticism)
			multiplier += IMPROVED_ATHL_JUMP;
	}
	if ((self->magic & LF_ENTITY_EFFECT_FLAGS_ENHANCED_JUMPING) != 0)
		multiplier += JUMP_SPELL_MULTIPLIER;
	return LF_PLAYER_MOTOR_JUMP_SPEED * multiplier;
}

/* the end of every step: velocity, grounding, state, footsteps */
static void
finish_step(
	LfPlayerMotor *self,
	const gfloat  *start,
	gfloat         delta
){
	guint k;

	for (k = 0; k < 3; k++)
		self->velocity[k] = (self->feet[k] - start[k]) / delta;
	self->state = derive_state(self);
	lf_motor_footsteps(self);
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
	gboolean was_grounded;
	gboolean on_ground;
	gboolean jumped;
	guint magic;
	guint k;

	g_return_if_fail(LF_IS_PLAYER_MOTOR(self));
	g_return_if_fail(input != NULL);

	if (!isfinite(delta) || delta <= 0.0f)
		return;
	delta = MIN(delta, MAX_DELTA);
	/* M7 acceptance: this step's contacts, filled by lf_motor_move() */
	self->contact_ground = LF_SCENE_OBJECT_LOAD_ID_NONE;
	self->contact_wall = LF_SCENE_OBJECT_LOAD_ID_NONE;
	/* M24: set by the ground lane's landing, when it is wedged */
	self->wedged = FALSE;

	/* sanitise the intent */
	in = *input;
	in.forward = isfinite(in.forward) ? CLAMP(in.forward, -1.0f, 1.0f) : 0.0f;
	in.right = isfinite(in.right) ? CLAMP(in.right, -1.0f, 1.0f) : 0.0f;
	in.up = isfinite(in.up) ? CLAMP(in.up, -1.0f, 1.0f) : 0.0f;
	in.yaw = isfinite(in.yaw) ? in.yaw : 0.0f;
	in.pitch = isfinite(in.pitch) ? CLAMP(in.pitch, -90.0f, 90.0f) : 0.0f;

	if (self->noclip) {
		step_noclip(self, &in, delta);
		return;
	}

	/*
	 * PlayerMotor.FreezeMotor: a restored climb holds still, then the
	 * motor cancels whatever movement it had (CancelMovement).
	 */
	if (self->freeze > 0.0f) {
		self->freeze -= delta;
		if (self->freeze <= 0.0f) {
			self->freeze = 0.0f;
			lf_motor_cancel_movement(self);
		}
		memset(self->velocity, 0, sizeof(self->velocity));
		return;
	}

	/*
	 * M5 (U5.2b): the constant flags of the player's effects.  A
	 * paralysed player gets no input (DFU FrictionMotor and
	 * AcrobatMotor ignore it) but still falls; a levitating one flies.
	 */
	magic = self->effects != NULL ? lf_effect_manager_get_flags(self->effects) : 0;
	self->magic = magic;
	if ((magic & LF_ENTITY_EFFECT_FLAGS_PARALYZED) != 0) {
		in.forward = 0.0f;
		in.right = 0.0f;
		in.up = 0.0f;
		in.jump = FALSE;
		in.crouch = FALSE;
	}
	if ((magic & LF_ENTITY_EFFECT_FLAGS_LEVITATING) != 0) {
		step_levitate(self, &in, delta);
		return;
	}

	memcpy(start, self->feet, sizeof(start));
	jumped = FALSE;

	/* movement lane: PlayerEnterExit's water tests for this body */
	lf_motor_water_update(self);

	/* 1. crouching and standing */
	update_height(self, &in, delta);

	/* 2. speed (not while on a wall: DFU keeps the last ground speed) */
	if (!self->climbing && !self->hanging && !lf_motor_parkour_holds(self))
		update_speed(self, &in);

	/* 3. ride whatever we stand on */
	follow_platform(self);

	/*
	 * M10 (U10.4): parkour runs first; a move, a hang or a free climb
	 * moved the body already.  A move that just ended stands the body on
	 * its top (grounded) or lets it fall on.
	 */
	if (lf_motor_parkour_step(self, &in, delta)) {
		if (lf_motor_parkour_holds(self)) {
			self->grounded = FALSE;
			self->grounded_time = 0.0f;
			self->platform_id = LF_SCENE_OBJECT_LOAD_ID_NONE;
			lf_motor_set_mode(self, LF_MOTOR_MODE_PARKOUR);
		} else {
			lf_motor_set_mode(self, LF_MOTOR_MODE_GROUND);
		}
		self->moving = in.forward != 0.0f || in.right != 0.0f;
		finish_step(self, start, delta);
		return;
	}

	/*
	 * movement lane: RappelMotor, ClimbingMotor and HangingMotor run
	 * before the ground motor (PlayerMotor.FixedUpdate); a body on a
	 * wall or ceiling moved already.
	 */
	lf_motor_rappel_checks(self, &in, delta);
	/* M10: the free climb takes the classic climb's place */
	if (((self->parkour_flags & LF_PARKOUR_FREE_CLIMB) == 0 && lf_motor_climbing_check(self, &in, delta)) |
	    lf_motor_hanging_checks(self, &in, delta)) {
		self->grounded = FALSE;
		self->grounded_time = 0.0f;
		self->platform_id = LF_SCENE_OBJECT_LOAD_ID_NONE;
		self->moving = in.forward != 0.0f || in.right != 0.0f;
		lf_motor_set_mode(self, self->hanging ? LF_MOTOR_MODE_HANG : LF_MOTOR_MODE_CLIMB);
		finish_step(self, start, delta);
		return;
	}

	/* movement lane: LevitateMotor's swimming takes over in water */
	if (self->swimming) {
		lf_motor_swim_step(self, &in, delta);
		lf_motor_set_mode(self, LF_MOTOR_MODE_SWIM);
		finish_step(self, start, delta);
		return;
	}

	/* movement lane: the rappel moved the body (no gravity, no input) */
	if (self->rappel_stage != LF_RAPPEL_INACTIVE) {
		self->grounded = FALSE;
		self->grounded_time = 0.0f;
		self->moving = FALSE;
		lf_motor_set_mode(self, LF_MOTOR_MODE_RAPPEL);
		finish_step(self, start, delta);
		return;
	}

	was_grounded = self->grounded;
	/* ClimbingMotor.WallEject: letting go of a wall stands on it */
	on_ground = self->grounded || self->wall_eject;

	/* 4. ground or air */
	if (on_ground) {
		gfloat forward[3];
		gfloat right[3];
		gfloat factor;
		gboolean may_jump;

		self->jumping = FALSE;
		factor = (in.forward != 0.0f && in.right != 0.0f) ? DIAGONAL_FACTOR : 1.0f;
		lf_motor_heading_vectors(in.yaw, forward, right);
		self->move[0] = (forward[0] * in.forward + right[0] * in.right) * factor * self->speed;
		self->move[1] = 0.0f;
		self->move[2] = (forward[2] * in.forward + right[2] * in.right) * factor * self->speed;
		self->moving = in.forward != 0.0f || in.right != 0.0f;

		/*
		 * AcrobatMotor.HandleJumpInput: no jumping while slow falling
		 * (M5) or swimming on an exterior water tile; 0.1 s on the
		 * ground first unless the player just let go of a wall.
		 */
		may_jump = (magic & LF_ENTITY_EFFECT_FLAGS_SLOW_FALLING) == 0 && !self->tile_swimming &&
		           (self->was_climbing || self->grounded_time >= JUMP_MIN_GROUNDED);
		if (in.jump && may_jump) {
			self->move[1] = jump_speed(self);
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
		lf_motor_init_fall(self);
	}

	/* M5 (U5.2b): the Jumping spell gives air control (DFU CheckAirControl) */
	if (!on_ground && (magic & LF_ENTITY_EFFECT_FLAGS_ENHANCED_JUMPING) != 0) {
		gfloat forward[3];
		gfloat right[3];
		gfloat factor;

		factor = (in.forward != 0.0f && in.right != 0.0f) ? DIAGONAL_FACTOR : 1.0f;
		lf_motor_heading_vectors(in.yaw, forward, right);
		self->move[0] = (forward[0] * in.forward + right[0] * in.right) * factor * self->speed;
		self->move[2] = (forward[2] * in.forward + right[2] * in.right) * factor * self->speed;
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
	/* M24: a fall's speed is capped (TERMINAL_SPEED): a body the collision
	 * held still kept gaining speed, 284 km/s after hours, and a move of
	 * kilometres a tick is one the controller does not make (the street
	 * at Daggerfall's (700.44, -316.80): the body hung there for good) */
	self->move[1] = MAX(self->move[1], -TERMINAL_SPEED);
	for (k = 0; k < 3; k++)
		motion[k] = self->move[k] * delta;

	lf_motor_move(self, motion, LF_PLAYER_MOTOR_STEP_HEIGHT,
	              was_grounded && !jumped, &move);

	/*
	 * M24: wedged.  A body whose fall the collision stops dead (no
	 * walkable floor under it, only steep faces: a roof's slope against a
	 * wall, a V between two slopes) stands there, as Unity's controller
	 * counts any contact below as ground: it walks, jumps and climbs out
	 * instead of hanging in the air, falling for ever (Daggerfall's
	 * street at (700.44, 326.65, -316.80), a gutter 7 m up).
	 */
	self->wedged = !move.grounded && motion[1] < 0.0f &&
	               start[1] - self->feet[1] < -motion[1] * WEDGED_SHARE;
	if (self->wedged)
		move.grounded = TRUE;

	/* movement lane: water walking stands on the surface */
	if (lf_motor_water_walk_clamp(self, start)) {
		move.grounded = TRUE;
		move.ground_load_id = LF_SCENE_OBJECT_LOAD_ID_NONE;
	}

	/* AcrobatMotor.HitHead */
	if (move.hit_ceiling && self->move[1] > 0.0f)
		self->move[1] = -self->move[1];

	/* airborne against a wall: keep only the speed that got through */
	if (!move.grounded && move.hit_wall) {
		self->move[0] = (self->feet[0] - start[0]) / delta;
		self->move[2] = (self->feet[2] - start[2]) / delta;
	}

	/* 6. landing */
	self->grounded = move.grounded && !(jumped && self->move[1] > 0.0f);
	if (self->grounded) {
		if (self->falling) {
			self->falling = FALSE;
			self->last_fall = MAX(0.0f, self->fall_start - self->feet[1]);
			/* AcrobatMotor.CheckFallingDamage: water tiles catch a fall */
			if (self->on_water_tile)
				self->last_fall = 0.0f;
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
	self->wall_eject = FALSE;
	self->was_climbing = FALSE;

	lf_motor_set_mode(self, self->tile_swimming ? LF_MOTOR_MODE_SWIM : LF_MOTOR_MODE_GROUND);
	finish_step(self, start, delta);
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
	 * a fall from here when there is none.  Walls, ceilings and rappels
	 * let go (ClimbingMotor.ClearStateOnRestore); water is tested
	 * afresh, without a splash.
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
	self->contact_ground = LF_SCENE_OBJECT_LOAD_ID_NONE;
	self->contact_wall = LF_SCENE_OBJECT_LOAD_ID_NONE;
	self->platform_id = LF_SCENE_OBJECT_LOAD_ID_NONE;
	self->freeze = 0.0f;
	lf_motor_climb_reset(self);
	lf_motor_parkour_reset(self);
	self->step_have_last = FALSE;
	self->step_distance = 0.0f;
	self->depth = lf_motor_water_depth(self);
	self->swimming = self->depth >= LF_WATER_DEPTH_SWIMMING;
	self->state = self->noclip ? LF_MOTOR_STATE_NOCLIP : LF_MOTOR_STATE_IDLE;
	if (!self->noclip)
		lf_motor_set_mode(self, self->swimming ? LF_MOTOR_MODE_SWIM : LF_MOTOR_MODE_GROUND);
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
	self->last_horizontal[0] += offset[0];
	self->last_horizontal[1] += offset[2];
	self->hang_last_horizontal[0] += offset[0];
	self->hang_last_horizontal[1] += offset[2];
	self->grapple_start[0] += offset[0];
	self->grapple_start[1] += offset[2];
	self->step_last[0] += offset[0];
	self->step_last[1] += offset[2];
	self->swoop_base[0] += offset[0];
	self->swoop_base[1] += offset[1];
	self->swoop_base[2] += offset[2];
	/* M10: the parkour move and the holds */
	{
		guint k;

		for (k = 0; k < 3; k++) {
			self->pk_from[k] += offset[k];
			self->pk_up[k] += offset[k];
			self->pk_to[k] += offset[k];
			self->pk_hold.face[k] += offset[k];
			self->pk_next.face[k] += offset[k];
			self->pk_hold.landing[k] += offset[k];
			self->pk_next.landing[k] += offset[k];
		}
		self->pk_hold.lip_y += offset[1];
		self->pk_next.lip_y += offset[1];
	}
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

gboolean
lf_player_motor_is_wedged(LfPlayerMotor *self)
{
	g_return_val_if_fail(LF_IS_PLAYER_MOTOR(self), FALSE);

	return self->grounded && self->wedged && !self->noclip;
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

/* M7 parity (U7.3): PlayerMotor.IsRiding with the speed changer's base */
void
lf_player_motor_set_ride_base(
	LfPlayerMotor *self,
	gfloat         base
){
	g_return_if_fail(LF_IS_PLAYER_MOTOR(self));

	self->ride_base = isfinite(base) && base > 0.0f ? base : 0.0f;
	if (self->ride_base > 0.0f)
		self->sneaking = FALSE;
}

gfloat
lf_player_motor_get_ride_base(LfPlayerMotor *self)
{
	g_return_val_if_fail(LF_IS_PLAYER_MOTOR(self), 0.0f);

	return self->ride_base;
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
		leave_water_and_walls(self);
		self->state = LF_MOTOR_STATE_NOCLIP;
		lf_motor_set_mode(self, LF_MOTOR_MODE_NOCLIP);
	} else {
		/* leaving noclip in mid air starts a fall from here */
		self->grounded = FALSE;
		self->falling = FALSE;
		self->jumping = FALSE;
		memset(self->move, 0, sizeof(self->move));
		self->state = LF_MOTOR_STATE_FALL;
		lf_motor_set_mode(self, LF_MOTOR_MODE_GROUND);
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

/* --- movement lane: modes, abilities, water, saves --- */

LfMotorMode
lf_player_motor_get_mode(LfPlayerMotor *self)
{
	g_return_val_if_fail(LF_IS_PLAYER_MOTOR(self), LF_MOTOR_MODE_GROUND);

	return self->mode;
}

void
lf_player_motor_set_abilities(
	LfPlayerMotor          *self,
	const LfMotorAbilities *abilities
){
	g_return_if_fail(LF_IS_PLAYER_MOTOR(self));
	g_return_if_fail(abilities != NULL);

	self->abilities = *abilities;
	self->abilities.running = CLAMP(abilities->running, 0, 100);
	self->abilities.jumping = CLAMP(abilities->jumping, 0, 100);
	self->abilities.swimming = CLAMP(abilities->swimming, 0, 100);
	self->abilities.climbing = CLAMP(abilities->climbing, 0, 100);
	self->abilities.luck = CLAMP(abilities->luck, 0, 100);
	self->abilities.climbing_bonus = CLAMP(abilities->climbing_bonus, 0, 100);
	self->abilities.athleticism = abilities->athleticism != FALSE;
	self->abilities.improved_athleticism = abilities->improved_athleticism != FALSE;
	self->abilities.overencumbered = abilities->overencumbered != FALSE;
}

void
lf_player_motor_get_abilities(
	LfPlayerMotor    *self,
	LfMotorAbilities *out
){
	g_return_if_fail(LF_IS_PLAYER_MOTOR(self));
	g_return_if_fail(out != NULL);

	*out = self->abilities;
}

void
lf_player_motor_set_random(
	LfPlayerMotor *self,
	LfRandom      *random
){
	g_return_if_fail(LF_IS_PLAYER_MOTOR(self));
	g_return_if_fail(random == NULL || LF_IS_RANDOM(random));

	if (random == NULL) {
		g_clear_object(&self->random);
		self->random = lf_random_new(0);
		return;
	}
	g_set_object(&self->random, random);
}

void
lf_player_motor_set_advanced_climbing(
	LfPlayerMotor *self,
	gboolean       advanced
){
	g_return_if_fail(LF_IS_PLAYER_MOTOR(self));

	advanced = advanced != FALSE;
	if (advanced == self->advanced_climbing)
		return;
	self->advanced_climbing = advanced;
	/* hanging and rappels exist only with the option */
	if (!advanced && (self->hanging || self->rappel_stage != LF_RAPPEL_INACTIVE))
		lf_motor_climb_reset(self);
}

gboolean
lf_player_motor_get_advanced_climbing(LfPlayerMotor *self)
{
	g_return_val_if_fail(LF_IS_PLAYER_MOTOR(self), FALSE);

	return self->advanced_climbing;
}

void
lf_player_motor_set_water(
	LfPlayerMotor *self,
	LfWater       *water
){
	g_return_if_fail(LF_IS_PLAYER_MOTOR(self));
	g_return_if_fail(water == NULL || LF_IS_WATER(water));

	g_set_object(&self->water, water);
}

LfWater *
lf_player_motor_get_water(LfPlayerMotor *self)
{
	g_return_val_if_fail(LF_IS_PLAYER_MOTOR(self), NULL);

	return self->water;
}

void
lf_player_motor_set_on_water_tile(
	LfPlayerMotor *self,
	gboolean       on_water
){
	g_return_if_fail(LF_IS_PLAYER_MOTOR(self));

	self->on_water_tile = on_water != FALSE;
}

gboolean
lf_player_motor_get_on_water_tile(LfPlayerMotor *self)
{
	g_return_val_if_fail(LF_IS_PLAYER_MOTOR(self), FALSE);

	return self->on_water_tile;
}

LfWaterDepth
lf_player_motor_get_water_depth(LfPlayerMotor *self)
{
	g_return_val_if_fail(LF_IS_PLAYER_MOTOR(self), LF_WATER_DEPTH_NONE);

	return self->depth;
}

gboolean
lf_player_motor_is_slipping(LfPlayerMotor *self)
{
	g_return_val_if_fail(LF_IS_PLAYER_MOTOR(self), FALSE);

	return self->climbing && self->slipping;
}

gboolean
lf_player_motor_can_save(LfPlayerMotor *self)
{
	g_return_val_if_fail(LF_IS_PLAYER_MOTOR(self), TRUE);

	return self->rappel_stage == LF_RAPPEL_INACTIVE;
}

/* --- state --- */

static GVariant *
vec3(const gfloat *v)
{
	return g_variant_new("(ddd)", (gdouble)v[0], (gdouble)v[1], (gdouble)v[2]);
}

/*
 * lf_player_motor_save_state:
 * Everything a step reads that a load must bring back.  The rappel is
 * not saved: lf_player_motor_can_save() refuses then (as DFU).
 */
GVariant *
lf_player_motor_save_state(LfPlayerMotor *self)
{
	GVariantBuilder builder;
	GVariant *parkour;
	gfloat feet[3];
	LfMotorMode mode;

	g_return_val_if_fail(LF_IS_PLAYER_MOTOR(self), NULL);

	/* M10: a parkour move in flight is saved where it ends */
	memcpy(feet, self->feet, sizeof(feet));
	parkour = lf_motor_parkour_save(self, feet);
	mode = self->mode;
	if (mode == LF_MOTOR_MODE_PARKOUR && !lf_motor_parkour_holds(self))
		mode = LF_MOTOR_MODE_GROUND;

	g_variant_builder_init(&builder, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add(&builder, "{sv}", "version", g_variant_new_int32(STATE_VERSION));
	g_variant_builder_add(&builder, "{sv}", "mode",
	                      g_variant_new_string(lf_enum_to_nick(LF_TYPE_MOTOR_MODE, (gint)mode)));
	g_variant_builder_add(&builder, "{sv}", "feet", vec3(feet));
	g_variant_builder_add(&builder, "{sv}", "move", vec3(self->move));
	g_variant_builder_add(&builder, "{sv}", "height", g_variant_new_double((gdouble)self->height));
	g_variant_builder_add(&builder, "{sv}", "crouched", g_variant_new_boolean(self->crouched));
	g_variant_builder_add(&builder, "{sv}", "grounded", g_variant_new_boolean(self->grounded));
	g_variant_builder_add(&builder, "{sv}", "jumping", g_variant_new_boolean(self->jumping));
	g_variant_builder_add(&builder, "{sv}", "falling", g_variant_new_boolean(self->falling));
	g_variant_builder_add(&builder, "{sv}", "fall-start", g_variant_new_double((gdouble)self->fall_start));
	g_variant_builder_add(&builder, "{sv}", "swimming", g_variant_new_boolean(self->swimming));
	g_variant_builder_add(&builder, "{sv}", "climbing", g_variant_new_boolean(self->climbing));
	g_variant_builder_add(&builder, "{sv}", "slipping", g_variant_new_boolean(self->slipping));
	g_variant_builder_add(&builder, "{sv}", "climb-start-timer",
	                      g_variant_new_double((gdouble)self->climb_start_timer));
	g_variant_builder_add(&builder, "{sv}", "climb-continue-timer",
	                      g_variant_new_double((gdouble)self->climb_continue_timer));
	g_variant_builder_add(&builder, "{sv}", "wall-direction", vec3(self->wall_dir));
	g_variant_builder_add(&builder, "{sv}", "hanging", g_variant_new_boolean(self->hanging));
	g_variant_builder_add(&builder, "{sv}", "parkour", parkour);
	return g_variant_ref_sink(g_variant_builder_end(&builder));
}

/* a finite (ddd) field */
static gboolean
lookup_vec3(
	GVariant     *state,
	const gchar  *key,
	gfloat       *out,
	GError      **error
){
	gdouble x;
	gdouble y;
	gdouble z;

	if (!g_variant_lookup(state, key, "(ddd)", &x, &y, &z)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "motor state: '%s' missing or not (ddd)", key);
		return FALSE;
	}
	if (!isfinite(x) || !isfinite(y) || !isfinite(z)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "motor state: '%s' is not finite", key);
		return FALSE;
	}
	out[0] = (gfloat)x;
	out[1] = (gfloat)y;
	out[2] = (gfloat)z;
	return TRUE;
}

static gboolean
lookup_double(
	GVariant     *state,
	const gchar  *key,
	gdouble       min,
	gdouble       max,
	gfloat       *out,
	GError      **error
){
	gdouble value;

	if (!g_variant_lookup(state, key, "d", &value)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "motor state: '%s' missing or not a double", key);
		return FALSE;
	}
	if (!isfinite(value) || value < min || value > max) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "motor state: '%s' out of range", key);
		return FALSE;
	}
	*out = (gfloat)value;
	return TRUE;
}

static gboolean
lookup_bool(
	GVariant     *state,
	const gchar  *key,
	gboolean     *out,
	GError      **error
){
	if (!g_variant_lookup(state, key, "b", out)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "motor state: '%s' missing or not a boolean", key);
		return FALSE;
	}
	return TRUE;
}

/*
 * lf_player_motor_restore_state:
 * Reads every field into a scratch copy first, so a bad state leaves
 * the motor untouched.  ClimbingMotor.RestoreSaveData: a restored climb
 * shows its message again, counts as touching the wall
 * (touchingSidesRestoreForce) and freezes the motor for a second.
 */
gboolean
lf_player_motor_restore_state(
	LfPlayerMotor  *self,
	GVariant       *state,
	GError        **error
){
	gint32 version;
	const gchar *mode_nick;
	gint mode;
	gfloat feet[3];
	gfloat move[3];
	gfloat wall[3];
	gfloat height;
	gfloat fall_start;
	gfloat start_timer;
	gfloat continue_timer;
	gboolean crouched;
	gboolean grounded;
	gboolean jumping;
	gboolean falling;
	gboolean swimming;
	gboolean climbing;
	gboolean slipping;
	gboolean hanging;
	gfloat length;
	g_autoptr(GVariant) parkour = NULL;

	g_return_val_if_fail(LF_IS_PLAYER_MOTOR(self), FALSE);
	g_return_val_if_fail(state != NULL, FALSE);

	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "motor state: not a{sv}");
		return FALSE;
	}
	/* version 1 (before M10) has no parkour entry: nothing held */
	if (!g_variant_lookup(state, "version", "i", &version) || version < 1 || version > STATE_VERSION) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "motor state: unknown version");
		return FALSE;
	}
	if (version >= 2) {
		parkour = g_variant_lookup_value(state, "parkour", G_VARIANT_TYPE_VARDICT);
		if (parkour == NULL) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "motor state: no 'parkour'");
			return FALSE;
		}
		if (!lf_motor_parkour_check(parkour, error))
			return FALSE;
	}
	if (!g_variant_lookup(state, "mode", "&s", &mode_nick) ||
	    !lf_enum_from_nick(LF_TYPE_MOTOR_MODE, mode_nick, &mode)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "motor state: bad 'mode'");
		return FALSE;
	}
	if (!lookup_vec3(state, "feet", feet, error) ||
	    !lookup_vec3(state, "move", move, error) ||
	    !lookup_vec3(state, "wall-direction", wall, error) ||
	    !lookup_double(state, "height", LF_PLAYER_MOTOR_SWIM_HEIGHT, LF_PLAYER_MOTOR_STANDING_HEIGHT,
	                   &height, error) ||
	    !lookup_double(state, "fall-start", -G_MAXFLOAT, G_MAXFLOAT, &fall_start, error) ||
	    !lookup_double(state, "climb-start-timer", 0.0, 3600.0, &start_timer, error) ||
	    !lookup_double(state, "climb-continue-timer", 0.0, 3600.0, &continue_timer, error) ||
	    !lookup_bool(state, "crouched", &crouched, error) ||
	    !lookup_bool(state, "grounded", &grounded, error) ||
	    !lookup_bool(state, "jumping", &jumping, error) ||
	    !lookup_bool(state, "falling", &falling, error) ||
	    !lookup_bool(state, "swimming", &swimming, error) ||
	    !lookup_bool(state, "climbing", &climbing, error) ||
	    !lookup_bool(state, "slipping", &slipping, error) ||
	    !lookup_bool(state, "hanging", &hanging, error))
		return FALSE;
	if (mode == LF_MOTOR_MODE_RAPPEL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "motor state: a rappel cannot be restored");
		return FALSE;
	}
	length = sqrtf(wall[0] * wall[0] + wall[2] * wall[2]);
	if (length > 1.001f || wall[1] != 0.0f) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "motor state: bad 'wall-direction'");
		return FALSE;
	}

	/* --- apply --- */
	lf_motor_climb_reset(self);
	lf_motor_parkour_reset(self);
	memcpy(self->feet, feet, sizeof(self->feet));
	memcpy(self->move, move, sizeof(self->move));
	memset(self->velocity, 0, sizeof(self->velocity));
	memcpy(self->wall_dir, wall, sizeof(self->wall_dir));
	self->height = height;
	self->crouched = crouched;
	self->grounded = grounded;
	self->grounded_time = 0.0f;
	self->jumping = jumping;
	self->falling = falling;
	self->fall_start = fall_start;
	self->plane_y = feet[1];
	self->platform_id = LF_SCENE_OBJECT_LOAD_ID_NONE;
	self->swimming = swimming;
	self->step_have_last = FALSE;
	self->step_distance = 0.0f;
	self->depth = lf_motor_water_depth(self);
	self->climbing = climbing;
	self->slipping = climbing && slipping;
	self->hanging = hanging && self->advanced_climbing;
	self->climb_start_timer = start_timer;
	self->climb_continue_timer = continue_timer;
	self->last_horizontal[0] = feet[0];
	self->last_horizontal[1] = feet[2];
	self->hang_last_horizontal[0] = feet[0];
	self->hang_last_horizontal[1] = feet[2];
	if (self->climbing || self->hanging) {
		self->touch_restore = TRUE;
		self->touch_sides = self->climbing;
		self->touch_above = self->hanging;
		self->freeze = RESTORE_FREEZE;
	}
	/* M10: a hang or a free climb comes back held (and frozen a second) */
	if (parkour != NULL)
		lf_motor_parkour_apply(self, parkour);
	if (lf_motor_parkour_holds(self)) {
		mode = LF_MOTOR_MODE_PARKOUR;
		self->grounded = FALSE;
		self->falling = FALSE;
		self->crouched = FALSE;
		self->height = LF_PLAYER_MOTOR_STANDING_HEIGHT;
		self->freeze = RESTORE_FREEZE;
	} else if ((LfMotorMode)mode == LF_MOTOR_MODE_PARKOUR) {
		mode = LF_MOTOR_MODE_GROUND;
	}
	if (!self->noclip)
		lf_motor_set_mode(self, (LfMotorMode)mode == LF_MOTOR_MODE_NOCLIP ? LF_MOTOR_MODE_GROUND
		                                                               : (LfMotorMode)mode);
	self->state = derive_state(self);
	return TRUE;
}

/*
 * lf_player_motor_get_contacts:
 * The contacts of the last lf_player_motor_step().
 */
void
lf_player_motor_get_contacts(
	LfPlayerMotor *self,
	guint64       *ground,
	guint64       *wall
){
	g_return_if_fail(LF_IS_PLAYER_MOTOR(self));

	if (ground != NULL)
		*ground = self->contact_ground;
	if (wall != NULL)
		*wall = self->contact_wall;
}

/* ------------------------------------------------------------------ */
/* M10 (U10.4): parkour accessors (the moves are in lf-motor-parkour.c) */

void
lf_player_motor_set_parkour(
	LfPlayerMotor  *self,
	LfParkourFlags  flags
){
	g_return_if_fail(LF_IS_PLAYER_MOTOR(self));

	flags &= LF_PARKOUR_ALL | LF_PARKOUR_X_ALL;
	if (flags == self->parkour_flags)
		return;
	self->parkour_flags = flags;
	/* off: let go of whatever was held (the next step falls) */
	if (flags == LF_PARKOUR_NONE && self->parkour != LF_PARKOUR_STATE_NONE) {
		gboolean held;

		held = lf_motor_parkour_holds(self);
		lf_motor_parkour_reset(self);
		if (held) {
			self->falling = TRUE;
			self->fall_start = self->feet[1];
			self->grounded = FALSE;
		}
		if (self->mode == LF_MOTOR_MODE_PARKOUR)
			lf_motor_set_mode(self, LF_MOTOR_MODE_GROUND);
	}
}

LfParkourFlags
lf_player_motor_get_parkour(LfPlayerMotor *self)
{
	g_return_val_if_fail(LF_IS_PLAYER_MOTOR(self), LF_PARKOUR_NONE);

	return self->parkour_flags;
}

LfParkourState
lf_player_motor_get_parkour_state(LfPlayerMotor *self)
{
	g_return_val_if_fail(LF_IS_PLAYER_MOTOR(self), LF_PARKOUR_STATE_NONE);

	return self->parkour;
}

gfloat
lf_player_motor_get_grip(LfPlayerMotor *self)
{
	g_return_val_if_fail(LF_IS_PLAYER_MOTOR(self), 0.0f);

	return CLAMP(self->pk_grip, 0.0f, 1.0f);
}

void
lf_player_motor_set_grip(
	LfPlayerMotor *self,
	gfloat         grip
){
	g_return_if_fail(LF_IS_PLAYER_MOTOR(self));

	if (!isfinite(grip))
		return;
	self->pk_grip = CLAMP(grip, 0.0f, 1.0f);
}

void
lf_player_motor_set_fatigue(
	LfPlayerMotor *self,
	gint           fatigue,
	gint           max_fatigue
){
	g_return_if_fail(LF_IS_PLAYER_MOTOR(self));

	if (max_fatigue <= 0) {
		self->fatigue = -1;
		self->max_fatigue = 0;
		return;
	}
	self->max_fatigue = max_fatigue;
	self->fatigue = CLAMP(fatigue, 0, max_fatigue);
}

gint
lf_player_motor_get_fatigue(LfPlayerMotor *self)
{
	g_return_val_if_fail(LF_IS_PLAYER_MOTOR(self), -1);

	return self->fatigue;
}

gboolean
lf_player_motor_get_parkour_hold(
	LfPlayerMotor *self,
	LfLedge       *out
){
	g_return_val_if_fail(LF_IS_PLAYER_MOTOR(self), FALSE);
	g_return_val_if_fail(out != NULL, FALSE);

	if (self->parkour != LF_PARKOUR_STATE_HANG && self->parkour != LF_PARKOUR_STATE_CLIMB) {
		memset(out, 0, sizeof(*out));
		out->result = LF_LEDGE_RESULT_NO_WALL;
		return FALSE;
	}
	*out = self->pk_moving ? self->pk_next : self->pk_hold;
	return TRUE;
}

gfloat
lf_player_motor_get_parkour_progress(LfPlayerMotor *self)
{
	g_return_val_if_fail(LF_IS_PLAYER_MOTOR(self), -1.0f);

	if (!self->pk_moving || self->pk_duration <= 0.0f)
		return -1.0f;
	return CLAMP(self->pk_time / self->pk_duration, 0.0f, 1.0f);
}

gfloat
lf_player_motor_get_jump_reach(
	LfPlayerMotor *self,
	gfloat         rise
){
	gfloat up;
	gfloat across;
	gfloat disc;
	gfloat t;

	g_return_val_if_fail(LF_IS_PLAYER_MOTOR(self), 0.0f);

	/* the jump's speed up and the run's (and push's) across; the time
	 * the feet come back down to @rise: up t - g t^2 / 2 = rise */
	up = jump_speed(self);
	across = run_speed(self->speed_attribute, self->abilities.running) + LF_PLAYER_MOTOR_JUMP_SPEED * JUMP_FORWARD_PUSH;
	disc = up * up - 2.0f * LF_PLAYER_MOTOR_GRAVITY * rise;
	if (disc < 0.0f)
		return 0.0f;
	t = (up + sqrtf(disc)) / LF_PLAYER_MOTOR_GRAVITY;
	return across * t;
}
