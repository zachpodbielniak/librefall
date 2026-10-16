/*
 * lf-enemy-ai.c - enemy senses, movement and attacks
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Ports the core of Daggerfall Unity's EnemySenses, EnemyMotor and
 * EnemyAttack (MIT):
 *
 *   senses   GetTargets' priority (seen +10, distance 30 - d), the
 *            infighting team rules, CanSeeTarget (range, field of view,
 *            eye-to-eye ray through the collision world), CanHearTarget
 *            (hearing range, blocked by static geometry), the give-up
 *            timer and the last known position;
 *   motor    TakeAction's approach / stop / strafe / back-off / retreat
 *            decisions (EvaluateMoveInForAttack and StrafeDecision with
 *            enhanced combat AI), turning at 20 degrees per classic
 *            update, capsule move-and-slide with gravity for walkers,
 *            free 3D movement for flyers and swimmers, FallCheck and a
 *            simple FindDetour around walls;
 *   attack   FixedUpdate's attack roll at classic update rate with the
 *            melee timer (ResetMeleeTimer), the facing and range checks
 *            of MeleeAnimation and MeleeDamage, and damage through
 *            lf_formulas_calculate_attack() and lf_entity_damage() at the
 *            billboard's hit frame.
 *
 * Everything advances from lf_enemy_ai_update()'s delta and draws its
 * randomness from the entity manager's LfRandom: deterministic.  Doors,
 * spells, bows, stealth and pacification arrive in later milestones.
 *
 * Portions ported from Daggerfall Unity (MIT License,
 * Copyright (C) 2009-2023 Daggerfall Workshop); see docs/licenses.org
 * and docs/entity/ai.org.
 */

#include "librefall.h"
#include "entity/lf-entity-private.h"
#include "combat/lf-casting-private.h"

#include <math.h>

/* DFU GameManager.classicUpdateInterval: classic decisions run at 16 Hz */
#define CLASSIC_INTERVAL (0.0625f)

/* DFU EnemyMotor: stop distance (enhanced AI), attack speed divisor */
#define STOP_DISTANCE         (1.7f)
#define ATTACK_SPEED_DIVISOR  (2.0f)

/* DFU TurnToTarget: degrees per classic update */
#define TURN_STEP (20.0f)

/* DFU TargetIsWithinYawAngle uses: turning done, attack start, hit */
#define MOVE_YAW_TOLERANCE   (5.625f)
#define ATTACK_YAW_TOLERANCE (22.5f)
#define HIT_YAW_TOLERANCE    (35.156f)

/* DFU EnemyAttack.MeleeDamage: always hits from this close */
#define POINT_BLANK (0.25f)

/* DFU EnemySenses field of view: classic 180, enhanced 190 degrees */
#define FOV_CLASSIC  (180.0f)
#define FOV_ENHANCED (190.0f)

/* DFU GiveUpTimer: 200 classic updates */
#define GIVE_UP_SECONDS (200.0f * CLASSIC_INTERVAL)

/* DFU PlayerSpeedChanger.dfWalkBase and MeshReader.GlobalScale */
#define WALK_BASE    (150.0f)
#define GLOBAL_SCALE (0.025f)

/* gravity of walking enemies (as the player motor's) */
#define GRAVITY (20.0f)

/* tall sprites crouch through doors (DFU doorCrouchingHeight) */
#define DOOR_CROUCH_HEIGHT (1.65f)

/* climbable step and walkable slope (as the player motor's) */
#define STEP_HEIGHT (0.4f)
#define MAX_SLOPE   (45.0f)

/* DFU FindDetour: seconds a detour is followed */
#define DETOUR_TIME (0.75f)

/* lowest Speed used for the attack roll (DFU speedFloor) */
#define SPEED_FLOOR (8)

/* a target's eye: DFU uses the controller centre plus a third of its height */
#define EYE_FRACTION (0.5f + 1.0f / 3.0f)

struct _LfEnemyAi {
	GObject         parent_instance;

	LfEnemy        *enemy;          /* weak: the enemy owns the AI */
	LfEntity       *target;         /* weak */
	LfEnemyAiState  state;

	gboolean        moving;         /* the last update moved the enemy */
	gfloat          classic_timer;  /* accumulator of classic updates */
	gboolean        classic_tick;   /* this update is a classic update */

	/* senses */
	gboolean        in_sight;
	gboolean        detected;
	gboolean        has_last_known;
	gfloat          last_known[3];
	gfloat          give_up;        /* seconds left of the pursuit */
	gfloat          distance;       /* to the target, or its last known position */
	gboolean        barked;
	gboolean        blocked;        /* the target's illusion hides it (M5) */

	/* motor */
	gfloat          velocity_y;
	gboolean        grounded;
	gfloat          change_state_timer;
	gfloat          move_in_timer;
	gboolean        move_in_for_attack;
	gfloat          retreat_multiplier;
	gboolean        pursuing;
	gboolean        retreating;
	gfloat          strafe_timer;
	gboolean        do_strafe;
	gboolean        strafe_left;
	gfloat          strafe_angle;   /* radians around the destination */
	gfloat          detour_timer;
	gfloat          detour_yaw;
	gboolean        detour_clockwise;

	/* attack */
	gfloat          melee_timer;
	gulong          attack_handler;
	LfEntityManager *manager;       /* weak, during an update (hit frame handler) */
};

G_DEFINE_FINAL_TYPE(LfEnemyAi, lf_enemy_ai, G_TYPE_OBJECT)

enum {
	SIGNAL_STATE_CHANGED,
	SIGNAL_ATTACKED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

static void
lf_enemy_ai_dispose(GObject *object)
{
	LfEnemyAi *self;

	self = LF_ENEMY_AI(object);
	g_clear_weak_pointer(&self->enemy);
	g_clear_weak_pointer(&self->target);
	g_clear_weak_pointer(&self->manager);
	G_OBJECT_CLASS(lf_enemy_ai_parent_class)->dispose(object);
}

static void
lf_enemy_ai_class_init(LfEnemyAiClass *klass)
{
	G_OBJECT_CLASS(klass)->dispose = lf_enemy_ai_dispose;

	/**
	 * LfEnemyAi::state-changed:
	 * @ai: the AI
	 * @state: the new #LfEnemyAiState
	 * @previous: the previous #LfEnemyAiState
	 */
	signals[SIGNAL_STATE_CHANGED] = g_signal_new("state-changed", G_TYPE_FROM_CLASS(klass),
		G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 2,
		LF_TYPE_ENEMY_AI_STATE, LF_TYPE_ENEMY_AI_STATE);

	/**
	 * LfEnemyAi::attacked:
	 * @ai: the AI
	 * @target: the #LfEntity attacked
	 * @damage: damage applied
	 * @hit: whether the attack connected
	 */
	signals[SIGNAL_ATTACKED] = g_signal_new("attacked", G_TYPE_FROM_CLASS(klass),
		G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 3,
		LF_TYPE_ENTITY, G_TYPE_INT, G_TYPE_BOOLEAN);
}

static void
lf_enemy_ai_init(LfEnemyAi *self)
{
	self->state = LF_ENEMY_AI_STATE_IDLE;
	self->move_in_for_attack = TRUE;
	self->retreat_multiplier = 2.25f;
	self->grounded = TRUE;
}

/* ------------------------------------------------------------------ */
/* Small helpers                                                        */

static void
set_state(
	LfEnemyAi      *self,
	LfEnemyAiState  state
){
	LfEnemyAiState previous;

	if (self->state == state)
		return;
	previous = self->state;
	self->state = state;
	g_signal_emit(self, signals[SIGNAL_STATE_CHANGED], 0, state, previous);
}

/* the entity's height: an enemy's sprite, the player's standing capsule */
static gfloat
entity_height(LfEntity *entity)
{
	gfloat height;

	/* an enemy built without a sprite counts as standing height */
	if (LF_IS_ENEMY(entity) && lf_enemy_get_billboard(LF_ENEMY(entity)) != NULL) {
		lf_mobile_billboard_get_size(lf_enemy_get_billboard(LF_ENEMY(entity)), NULL, &height);
		return MAX(height, 0.2f);
	}
	return LF_PLAYER_MOTOR_STANDING_HEIGHT;
}

/* an entity's eye (DFU: controller centre plus a third of its height) */
static void
entity_eye(
	LfEntity *entity,
	gfloat   *out
){
	lf_entity_get_position(entity, out);
	out[1] += entity_height(entity) * EYE_FRACTION;
}

static gboolean
config_bool(
	LfEntityManager *manager,
	const gchar     *name
){
	gboolean value;

	value = FALSE;
	g_object_get(lf_entity_manager_get_config(manager), name, &value, NULL);
	return value;
}

/* whether @point lies within @tolerance degrees of the enemy's heading */
static gboolean
within_yaw(
	LfEntity     *entity,
	const gfloat *point,
	gfloat        tolerance
){
	gfloat feet[3];

	lf_entity_get_position(entity, feet);
	if (lf_entity_distance_xz(feet, point) < 1e-4f)
		return TRUE;
	return fabsf(lf_entity_angle_delta(lf_entity_get_yaw(entity),
	                                   lf_entity_yaw_towards(feet, point))) < tolerance;
}

/* DFU EnemyMotor.CanFly: flying and spectral enemies */
static gboolean
can_fly(const LfMobileEnemy *definition)
{
	return definition->behaviour == LF_MOBILE_BEHAVIOUR_FLYING ||
	       definition->behaviour == LF_MOBILE_BEHAVIOUR_SPECTRAL;
}

/* ------------------------------------------------------------------ */
/* Senses                                                               */

/*
 * lf_enemy_ai_can_see:
 * DFU CanSeeTarget: within sight range, inside the field of view and
 * nothing of the world between the two eyes.  Without a collision world
 * only range and field of view count.
 */
gboolean
lf_enemy_ai_can_see(
	LfEnemyAi       *self,
	LfEntityManager *manager,
	LfEntity        *other
){
	LfCollisionWorld *collision;
	const LfMobileEnemy *definition;
	LfCollisionHit hit;
	gfloat feet[3];
	gfloat other_feet[3];
	gfloat eye[3];
	gfloat other_eye[3];
	gfloat direction[3];
	gfloat distance;
	gfloat range;
	gfloat fov;

	g_return_val_if_fail(LF_IS_ENEMY_AI(self), FALSE);
	g_return_val_if_fail(LF_IS_ENTITY_MANAGER(manager), FALSE);
	g_return_val_if_fail(LF_IS_ENTITY(other), FALSE);

	if (self->enemy == NULL || LF_ENTITY(self->enemy) == other)
		return FALSE;

	/* --- range --- */
	definition = lf_enemy_get_definition(self->enemy);
	lf_entity_get_position(LF_ENTITY(self->enemy), feet);
	lf_entity_get_position(other, other_feet);
	distance = lf_entity_distance(feet, other_feet);
	range = LF_ENEMY_AI_SIGHT_RANGE + (gfloat)definition->sight_modifier;
	if (distance >= range)
		return FALSE;

	/* --- field of view --- */
	fov = config_bool(manager, "enhancements-enhanced-combat-ai") ? FOV_ENHANCED : FOV_CLASSIC;
	if (!within_yaw(LF_ENTITY(self->enemy), other_feet, fov * 0.5f))
		return FALSE;

	/* --- line of sight, eye to eye --- */
	collision = lf_entity_manager_get_collision_world(manager);
	if (collision == NULL)
		return TRUE;
	entity_eye(LF_ENTITY(self->enemy), eye);
	entity_eye(other, other_eye);
	direction[0] = other_eye[0] - eye[0];
	direction[1] = other_eye[1] - eye[1];
	direction[2] = other_eye[2] - eye[2];
	distance = sqrtf(direction[0] * direction[0] + direction[1] * direction[1] +
	                 direction[2] * direction[2]);
	if (distance < 1e-4f)
		return TRUE;
	direction[0] /= distance;
	direction[1] /= distance;
	direction[2] /= distance;
	return !lf_collision_world_raycast(collision, eye, direction, distance, &hit);
}

/*
 * can_hear:
 * DFU CanHearTarget: within hearing range and no static geometry (doors
 * and other objects do not block) between them.
 */
static gboolean
can_hear(
	LfEnemyAi       *self,
	LfEntityManager *manager,
	LfEntity        *other
){
	LfCollisionWorld *collision;
	LfCollisionHit hit;
	gfloat feet[3];
	gfloat other_feet[3];
	gfloat direction[3];
	gfloat distance;

	lf_entity_get_position(LF_ENTITY(self->enemy), feet);
	lf_entity_get_position(other, other_feet);
	distance = lf_entity_distance(feet, other_feet);
	if (distance >= LF_ENEMY_AI_HEARING_RANGE +
	                (gfloat)lf_enemy_get_definition(self->enemy)->hearing_modifier)
		return FALSE;
	collision = lf_entity_manager_get_collision_world(manager);
	if (collision == NULL || distance < 1e-4f)
		return TRUE;
	entity_eye(LF_ENTITY(self->enemy), feet);
	entity_eye(other, other_feet);
	direction[0] = other_feet[0] - feet[0];
	direction[1] = other_feet[1] - feet[1];
	direction[2] = other_feet[2] - feet[2];
	distance = sqrtf(direction[0] * direction[0] + direction[1] * direction[1] +
	                 direction[2] * direction[2]);
	if (distance < 1e-4f)
		return TRUE;
	direction[0] /= distance;
	direction[1] /= distance;
	direction[2] /= distance;
	if (!lf_collision_world_raycast(collision, feet, direction, distance, &hit))
		return TRUE;
	return hit.object_load_id != LF_SCENE_OBJECT_LOAD_ID_NONE;
}

/*
 * may_target:
 * DFU GetTargets' rules: the player when hostile; other enemies only
 * with enemy infighting and of another team (allies of the player fight
 * every hostile enemy).  Dead entities never.
 */
static gboolean
may_target(
	LfEnemyAi       *self,
	LfEntityManager *manager,
	LfEntity        *other,
	gboolean         infighting
){
	LfEntity *me;

	me = LF_ENTITY(self->enemy);
	if (other == me || lf_entity_is_dead(other))
		return FALSE;
	if (LF_IS_PLAYER(other))
		return lf_enemy_is_hostile(self->enemy) &&
		       lf_entity_get_team(me) != LF_MOBILE_TEAM_PLAYER_ALLY;
	if (!LF_IS_ENEMY(other))
		return FALSE;
	if (lf_entity_get_team(me) == LF_MOBILE_TEAM_PLAYER_ALLY)
		return lf_enemy_is_hostile(LF_ENEMY(other));
	(void)manager;
	return infighting && lf_entity_get_team(other) != lf_entity_get_team(me);
}

/*
 * pick_target:
 * The highest priority candidate: seen +10, closer is better (30 - d).
 * Candidates neither seen nor heard are not considered.
 */
static LfEntity *
pick_target(
	LfEnemyAi       *self,
	LfEntityManager *manager
){
	LfEntity *best;
	LfPlayer *player;
	gfloat best_priority;
	gfloat feet[3];
	gboolean infighting;
	guint count;
	guint i;

	infighting = config_bool(manager, "enhancements-enemy-infighting");
	lf_entity_get_position(LF_ENTITY(self->enemy), feet);
	best = NULL;
	best_priority = -1.0f;

	player = lf_entity_manager_get_player(manager);
	count = lf_entity_manager_get_count(manager);
	for (i = 0; i <= count; i++) {
		LfEntity *candidate;
		gfloat other[3];
		gfloat priority;
		gboolean see;

		candidate = i < count ? lf_entity_manager_get_entity(manager, i) :
		            (player != NULL ? LF_ENTITY(player) : NULL);
		if (candidate == NULL || !may_target(self, manager, candidate, infighting))
			continue;
		see = lf_enemy_ai_can_see(self, manager, candidate);
		if (!see && !can_hear(self, manager, candidate))
			continue;
		lf_entity_get_position(candidate, other);
		priority = (see ? 10.0f : 0.0f) + MAX(30.0f - lf_entity_distance(feet, other), 0.0f);
		if (priority > best_priority) {
			best_priority = priority;
			best = candidate;
		}
	}
	return best;
}

/*
 * sense:
 * Target upkeep (a dead or no longer valid target is dropped), a new
 * target at classic rate, then sight and hearing of the target: seen or
 * heard refreshes the last known position and the give-up timer.
 */
/*
 * blocked_by_illusion:
 * DFU EnemySenses.BlockedByIllusionEffect (M5 integration), rolled every
 * classic update: enemies that see through invisibility are never
 * fooled; an invisible target always hides; Chameleon is seen through 8
 * times in 100, Shadow 4.
 */
static gboolean
blocked_by_illusion(
	LfEnemyAi       *self,
	LfEntityManager *manager
){
	LfEffectManager *effects;
	guint concealment;
	gint chance;

	if (self->target == NULL || lf_enemy_get_definition(self->enemy)->sees_through_invisibility)
		return FALSE;
	effects = lf_entity_get_effects(self->target);
	if (effects == NULL)
		return FALSE;
	concealment = (guint)lf_effect_manager_get_concealment(effects);
	if ((concealment & (LF_CONCEALMENT_INVISIBLE_NORMAL | LF_CONCEALMENT_INVISIBLE_TRUE)) != 0)
		return TRUE;
	if ((concealment & (LF_CONCEALMENT_BLENDING_NORMAL | LF_CONCEALMENT_BLENDING_TRUE)) != 0)
		chance = 8;
	else if ((concealment & (LF_CONCEALMENT_SHADE_NORMAL | LF_CONCEALMENT_SHADE_TRUE)) != 0)
		chance = 4;
	else
		return FALSE;
	/* Dice100.FailedRoll */
	return lf_random_range(lf_entity_manager_get_random(manager), 1, 101) > chance;
}

static void
sense(
	LfEnemyAi       *self,
	LfEntityManager *manager,
	gfloat           delta
){
	gboolean infighting;
	gfloat feet[3];
	gfloat other[3];

	/* a dead target, or the player once the enemy is no longer hostile,
	 * is dropped; a forced enemy target (revenge) stays */
	infighting = config_bool(manager, "enhancements-enemy-infighting");
	if (self->target != NULL &&
	    (lf_entity_is_dead(self->target) ||
	     (LF_IS_PLAYER(self->target) && !may_target(self, manager, self->target, infighting))))
		g_clear_weak_pointer(&self->target);

	if (self->target == NULL && self->classic_tick) {
		LfEntity *found;

		found = pick_target(self, manager);
		if (found != NULL)
			g_set_weak_pointer(&self->target, found);
	}
	if (self->target == NULL) {
		self->in_sight = FALSE;
		self->detected = FALSE;
		return;
	}

	self->in_sight = lf_enemy_ai_can_see(self, manager, self->target);
	if (self->classic_tick)
		self->blocked = blocked_by_illusion(self, manager);
	if (!self->blocked &&
	    (self->in_sight || (self->detected && can_hear(self, manager, self->target)) ||
	     (!self->has_last_known && can_hear(self, manager, self->target)))) {
		self->detected = TRUE;
		lf_entity_get_position(self->target, self->last_known);
		self->has_last_known = TRUE;
		self->give_up = GIVE_UP_SECONDS;
	} else {
		self->detected = FALSE;
		self->give_up -= delta;
	}

	lf_entity_get_position(LF_ENTITY(self->enemy), feet);
	if (self->in_sight) {
		lf_entity_get_position(self->target, other);
		self->distance = lf_entity_distance(feet, other);
	} else if (self->has_last_known) {
		self->distance = lf_entity_distance(feet, self->last_known);
	}

	/* the bark when the player is first noticed (DFU EnemySounds) */
	if (self->detected && !self->barked && LF_IS_PLAYER(self->target)) {
		self->barked = TRUE;
		lf_entity_manager_emit_sound_private(manager, lf_enemy_get_definition(self->enemy)->bark_sound,
		                                     feet);
	}
}

/* ------------------------------------------------------------------ */
/* Motor                                                                */

/* DFU SetChangeStateTimer (enhanced AI only) */
static void
set_change_state_timer(
	LfEnemyAi *self,
	LfRandom  *random,
	gboolean   enhanced
){
	if (!enhanced)
		return;
	if (self->change_state_timer <= 0.0f)
		self->change_state_timer = lf_random_float_range(random, 0.2f, 0.8f);
}

/*
 * evaluate_move_in:
 * DFU EvaluateMoveInForAttack: classic always attacks; enhanced AI
 * compares levels and may retreat for a while (fleeing).
 */
static void
evaluate_move_in(
	LfEnemyAi *self,
	LfRandom  *random,
	gboolean   enhanced
){
	gint level_mod;
	gint roll;

	if (!enhanced || !self->in_sight || self->target == NULL) {
		self->move_in_for_attack = TRUE;
		return;
	}
	/* a player with the weapon sheathed is no threat */
	if (LF_IS_PLAYER(self->target) && !lf_player_is_weapon_ready(LF_PLAYER(self->target))) {
		self->move_in_for_attack = TRUE;
		return;
	}
	self->move_in_timer = (gfloat)lf_random_range(random, 1, 3);
	level_mod = CLAMP((lf_entity_get_level(LF_ENTITY(self->enemy)) -
	                   lf_entity_get_level(self->target)) / 2, -4, 4);
	roll = lf_random_range(random, level_mod, 10 + level_mod);
	self->move_in_for_attack = roll > 4;
	if (!self->move_in_for_attack) {
		self->retreat_multiplier = 2.25f + 2.25f * 0.25f * (gfloat)(2 - roll);
		self->strafe_left = lf_random_range(random, 0, 2) == 0;
	}
}

/* DFU StrafeDecision: one time in four, for one to two seconds */
static void
strafe_decision(
	LfEnemyAi    *self,
	LfRandom     *random,
	const gfloat *destination
){
	gfloat feet[3];

	self->do_strafe = lf_random_range(random, 0, 4) == 0;
	self->strafe_timer = lf_random_float_range(random, 1.0f, 2.0f);
	if (!self->do_strafe)
		return;
	self->strafe_left = lf_random_range(random, 0, 2) == 0;
	lf_entity_get_position(LF_ENTITY(self->enemy), feet);
	self->strafe_angle = atan2f(feet[0] - destination[0], feet[2] - destination[2]);
}

/* DFU TurnToTarget: towards @yaw by at most TURN_STEP per classic update */
static void
turn_towards(
	LfEnemyAi *self,
	gfloat     yaw
){
	LfEntity *entity;
	gfloat delta;

	if (!self->classic_tick)
		return;
	entity = LF_ENTITY(self->enemy);
	delta = lf_entity_angle_delta(lf_entity_get_yaw(entity), yaw);
	delta = CLAMP(delta, -TURN_STEP, TURN_STEP);
	lf_entity_set_yaw(entity, fmodf(lf_entity_get_yaw(entity) + delta + 360.0f, 360.0f));
}

/*
 * ground_ahead:
 * DFU FallCheck: ground within half the height plus 1.5 m one metre
 * ahead, for walkers.
 */
static gboolean
ground_ahead(
	LfEnemyAi        *self,
	LfCollisionWorld *collision,
	gfloat            dir_x,
	gfloat            dir_z,
	gfloat            height
){
	gfloat probe[3];

	if (collision == NULL)
		return TRUE;
	lf_entity_get_position(LF_ENTITY(self->enemy), probe);
	probe[0] += dir_x;
	probe[2] += dir_z;
	probe[1] += STEP_HEIGHT;
	return lf_collision_world_probe_ground(collision, probe, height * 0.5f + 1.5f + STEP_HEIGHT, NULL);
}

/*
 * move:
 * Moves the enemy by @motion (metres this update): capsule
 * move-and-slide through the collision world, or a plain translation
 * without one.  Walkers get gravity.  Returns the horizontal distance
 * actually travelled.
 */
static gfloat
move(
	LfEnemyAi       *self,
	LfEntityManager *manager,
	const gfloat    *motion,
	gboolean         flies,
	gfloat           delta
){
	LfCollisionWorld *collision;
	LfCollisionMove result;
	LfEntity *entity;
	gfloat feet[3];
	gfloat step[3];
	gfloat height;

	entity = LF_ENTITY(self->enemy);
	lf_entity_get_position(entity, feet);
	step[0] = motion[0];
	step[1] = motion[1];
	step[2] = motion[2];
	if (!flies) {
		self->velocity_y -= GRAVITY * delta;
		step[1] = self->velocity_y * delta;
	}

	collision = lf_entity_manager_get_collision_world(manager);
	if (collision == NULL) {
		if (!flies)
			step[1] = 0.0f;
		feet[0] += step[0];
		feet[1] += step[1];
		feet[2] += step[2];
		lf_entity_set_position(entity, feet);
		self->grounded = TRUE;
		self->velocity_y = 0.0f;
		return sqrtf(step[0] * step[0] + step[2] * step[2]);
	}

	height = MIN(entity_height(entity), DOOR_CROUCH_HEIGHT);
	height = MAX(height, 2.0f * LF_ENEMY_AI_RADIUS + 0.05f);
	lf_collision_world_move_capsule(collision, feet, LF_ENEMY_AI_RADIUS, height, step,
	                                flies ? 0.0f : STEP_HEIGHT, MAX_SLOPE, &result);
	self->grounded = result.grounded;
	if (result.grounded || result.hit_ceiling)
		self->velocity_y = 0.0f;
	lf_entity_set_position(entity, result.position);
	return lf_entity_distance_xz(feet, result.position);
}

/*
 * attempt_move:
 * DFU AttemptMove: turn first (classic AI, or a target out of sight,
 * turns in place), then move along @yaw (backing away or strafing),
 * detouring at 45 degree steps around walls and drops.
 */
static void
attempt_move(
	LfEnemyAi       *self,
	LfEntityManager *manager,
	const gfloat    *destination,
	gfloat           speed,
	gboolean         back_away,
	gboolean         strafe,
	gfloat           strafe_distance,
	gboolean         enhanced,
	gfloat           delta
){
	const LfMobileEnemy *definition;
	LfCollisionWorld *collision;
	LfEntity *entity;
	gfloat feet[3];
	gfloat aim[3];
	gfloat motion[3];
	gfloat yaw;
	gfloat move_yaw;
	gfloat dir_x;
	gfloat dir_z;
	gfloat moved;
	gfloat height;
	gboolean flies;
	guint attempt;

	entity = LF_ENTITY(self->enemy);
	definition = lf_enemy_get_definition(self->enemy);
	flies = can_fly(definition) || definition->behaviour == LF_MOBILE_BEHAVIOUR_AQUATIC;
	collision = lf_entity_manager_get_collision_world(manager);
	lf_entity_get_position(entity, feet);
	self->pursuing = !back_away && !strafe;
	self->retreating = back_away || strafe;

	/* --- where to --- */
	aim[0] = destination[0];
	aim[1] = destination[1];
	aim[2] = destination[2];
	if (strafe) {
		aim[0] = destination[0] + sinf(self->strafe_angle) * strafe_distance;
		aim[2] = destination[2] + cosf(self->strafe_angle) * strafe_distance;
		if (lf_entity_distance_xz(aim, feet) <= 0.2f)
			self->strafe_angle += self->strafe_left ? 0.0174533f : -0.0174533f;
	}
	yaw = lf_entity_yaw_towards(feet, destination);
	if (self->detour_timer > 0.0f)
		yaw = self->detour_yaw;

	/* --- turn --- */
	if (fabsf(lf_entity_angle_delta(lf_entity_get_yaw(entity), yaw)) >= MOVE_YAW_TOLERANCE) {
		turn_towards(self, yaw);
		if (!enhanced || !self->in_sight)
			return;
	}

	/* --- the motion --- */
	move_yaw = strafe ? lf_entity_yaw_towards(feet, aim) : yaw;
	if (back_away)
		move_yaw += 180.0f;
	lf_entity_yaw_forward(move_yaw, &dir_x, &dir_z);
	height = entity_height(entity);

	set_change_state_timer(self, lf_entity_manager_get_random(manager), enhanced);
	for (attempt = 0; attempt < 8; attempt++) {
		/* a walker does not step off a ledge (FallCheck) */
		if (flies || ground_ahead(self, collision, dir_x, dir_z, height))
			break;
		if (back_away || strafe)
			return;
		move_yaw += self->detour_clockwise ? 45.0f : -45.0f;
		lf_entity_yaw_forward(move_yaw, &dir_x, &dir_z);
		self->detour_yaw = move_yaw;
		self->detour_timer = DETOUR_TIME;
	}
	if (attempt == 8)
		return;

	motion[0] = dir_x * speed * delta;
	motion[2] = dir_z * speed * delta;
	motion[1] = 0.0f;
	if (flies) {
		gfloat vertical;
		gfloat horizontal;

		/* flyers and swimmers aim at the target's face (DFU GetDestination) */
		vertical = aim[1] + (self->target != NULL ? entity_height(self->target) * 0.5f : 0.0f) -
		           (feet[1] + height * 0.5f);
		horizontal = MAX(lf_entity_distance_xz(feet, aim), 0.01f);
		motion[1] = CLAMP(vertical / horizontal, -1.0f, 1.0f) * speed * delta;
		if (back_away)
			motion[1] = 0.0f;
	}

	moved = move(self, manager, motion, flies, delta);

	/* stuck against a wall: detour 45 degrees for a while (FindDetour) */
	if (!back_away && !strafe && moved < 0.25f * speed * delta && self->detour_timer <= 0.0f) {
		self->detour_clockwise = !self->detour_clockwise;
		self->detour_yaw = yaw + (self->detour_clockwise ? 45.0f : -45.0f);
		self->detour_timer = DETOUR_TIME;
	}
	self->moving = moved > 1e-4f;
}

/* ------------------------------------------------------------------ */
/* Attack                                                               */

/*
 * DFU EnemyAttack.ResetMeleeTimer, in seconds: the player's level
 * shortens the wait, the player's reflexes lengthen it below average
 * and shorten it above (450 classic ticks per step, as DFU intends).
 */
static void
reset_melee_timer(
	LfEnemyAi       *self,
	LfEntityManager *manager
){
	LfPlayer *player;
	gfloat timer;
	gint level;
	gint reflexes;

	player = lf_entity_manager_get_player(manager);
	level = player != NULL ? lf_entity_get_level(LF_ENTITY(player)) : 1;
	reflexes = player != NULL ? (gint)lf_player_get_reflexes(player)
	                          : LF_FORMULAS_REFLEXES_AVERAGE;
	timer = (gfloat)lf_random_range(lf_entity_manager_get_random(manager), 1500, 3001);
	timer -= 50.0f * (gfloat)(level - 10);
	timer += 450.0f * (gfloat)(reflexes - LF_FORMULAS_REFLEXES_AVERAGE);
	self->melee_timer = MAX(timer, 0.0f) / 980.0f;
}

/*
 * pick_attack_variant:
 * DFU ApplyEnemyState: a Dice100 roll walks the chances of sequences
 * 2..5; the first sequence otherwise.
 */
static guint
pick_attack_variant(
	const LfMobileEnemy *definition,
	LfRandom            *random
){
	gint roll;
	guint i;

	roll = lf_random_dice100(random);
	for (i = 1; i < 5; i++) {
		if (definition->n_attack_frames[i] > 0 && roll <= definition->attack_chances[i])
			return i;
		roll -= definition->attack_chances[i];
	}
	return 0;
}

/* ------------------------------------------------------------------ */
/* M5 (U5.3): spells                                                    */

/*
 * try_spell:
 * DFU EnemyMotor.DoTouchSpell and DoRangedAttack's spell branch, at
 * classic rate with the target seen and detected, in front (22.5
 * degrees) and no other one-shot playing: within melee reach once the
 * melee timer ran out, or between the ranged distances one time in
 * LF_CASTING_ENEMY_RANGED_ODDS.  lf_enemy_spells_try_cast() picks the
 * spell (none may fit) and casts it.  TRUE when a spell was cast (the
 * melee attack waits).
 */
static gboolean
try_spell(
	LfEnemyAi       *self,
	LfEntityManager *manager
){
	g_autoptr(GError) error = NULL;
	LfSession *session;
	LfRandom *random;
	gfloat target_feet[3];
	gboolean touch;
	gboolean ranged;

	if (!self->classic_tick || self->target == NULL || !self->in_sight || !self->detected ||
	    self->blocked)
		return FALSE;
	if (lf_spellbook_get_count(lf_entity_get_spellbook(LF_ENTITY(self->enemy))) == 0 ||
	    lf_mobile_billboard_is_playing_one_shot(lf_enemy_get_billboard(self->enemy)))
		return FALSE;
	session = lf_effect_manager_get_session(lf_entity_get_effects(LF_ENTITY(self->enemy)));
	if (session == NULL)
		return FALSE;
	lf_entity_get_position(self->target, target_feet);
	if (!within_yaw(LF_ENTITY(self->enemy), target_feet, ATTACK_YAW_TOLERANCE))
		return FALSE;

	random = lf_entity_manager_get_random(manager);
	touch = self->melee_timer <= 0.0f && self->distance <= LF_ENEMY_AI_MELEE_RANGE;
	ranged = self->distance > LF_CASTING_ENEMY_MIN_RANGED &&
	         self->distance < LF_CASTING_ENEMY_MAX_RANGED &&
	         lf_random_range(random, 0, LF_CASTING_ENEMY_RANGED_ODDS) == 0;
	if (!touch && !ranged)
		return FALSE;
	if (!lf_enemy_spells_try_cast(self->enemy, session, self->target, &error)) {
		if (error != NULL)
			g_debug("enemy ai: spell: %s", error->message);
		return FALSE;
	}
	if (touch)
		reset_melee_timer(self, manager);
	return TRUE;
}

/*
 * try_attack:
 * DFU EnemyAttack.FixedUpdate + MeleeAnimation: at classic rate, with
 * the melee timer run out, a Speed roll, the target in sight, in front
 * and within melee range starts the primary attack animation.
 */
static void
try_attack(
	LfEnemyAi       *self,
	LfEntityManager *manager
){
	const LfMobileEnemy *definition;
	LfMobileBillboard *billboard;
	LfRandom *random;
	gfloat target_feet[3];
	gfloat feet[3];
	gint speed;

	if (!self->classic_tick || self->target == NULL || !self->in_sight || self->blocked ||
	    self->melee_timer > 0.0f)
		return;
	billboard = lf_enemy_get_billboard(self->enemy);
	if (lf_mobile_billboard_is_playing_one_shot(billboard))
		return;
	random = lf_entity_manager_get_random(manager);
	speed = MAX(lf_entity_get_attribute(LF_ENTITY(self->enemy), LF_ATTRIBUTE_SPEED), SPEED_FLOOR);
	if (lf_random_range(random, 0, speed) < (speed >> 3) + 6)
		return;
	lf_entity_get_position(self->target, target_feet);
	if (!within_yaw(LF_ENTITY(self->enemy), target_feet, ATTACK_YAW_TOLERANCE) ||
	    self->distance > LF_ENEMY_AI_MELEE_RANGE)
		return;

	definition = lf_enemy_get_definition(self->enemy);
	if (!lf_mobile_billboard_set_state(billboard, LF_MOBILE_STATE_PRIMARY_ATTACK,
	                                   pick_attack_variant(definition, random)))
		return;
	set_state(self, LF_ENEMY_AI_STATE_ATTACKING);
	lf_entity_get_position(LF_ENTITY(self->enemy), feet);
	lf_entity_manager_emit_sound_private(manager, definition->attack_sound, feet);
	reset_melee_timer(self, manager);
}

/*
 * on_attack_frame:
 * DFU MeleeDamage at the hit frame: the target must still be in sight
 * and either point blank or within melee range and in front; the
 * formulas decide hit and damage, lf_entity_damage() applies it.  The
 * player tallies Dodging for every attack against them.
 */
static void
on_attack_frame(
	LfMobileBillboard *billboard,
	LfMobileState      state,
	gpointer           user_data
){
	g_autoptr(LfEntity) target = NULL;
	LfEnemyAi *self;
	LfEntityManager *manager;
	LfAttackResult result;
	LfItem *weapon;
	LfEntity *me;
	gfloat feet[3];
	gfloat target_feet[3];
	gfloat distance;
	gint damage;

	(void)billboard;
	self = LF_ENEMY_AI(user_data);
	manager = self->manager;
	if (state != LF_MOBILE_STATE_PRIMARY_ATTACK || self->enemy == NULL || manager == NULL ||
	    self->target == NULL)
		return;
	me = LF_ENTITY(self->enemy);
	if (lf_entity_is_dead(me) || lf_entity_is_dead(self->target))
		return;
	target = (LfEntity *)g_object_ref(self->target);

	/* --- in reach? --- */
	lf_entity_get_position(me, feet);
	lf_entity_get_position(target, target_feet);
	distance = lf_entity_distance(feet, target_feet);
	if (!lf_enemy_ai_can_see(self, manager, target) ||
	    !(distance <= POINT_BLANK ||
	      (distance <= LF_ENEMY_AI_MELEE_RANGE && within_yaw(me, target_feet, HIT_YAW_TOLERANCE)))) {
		g_signal_emit(self, signals[SIGNAL_ATTACKED], 0, target, 0, FALSE);
		return;
	}

	/* --- the formulas --- */
	weapon = lf_equip_table_get_item(lf_entity_get_equipment(me), LF_EQUIP_SLOT_RIGHT_HAND);
	lf_formulas_calculate_attack(me, target, weapon, LF_SWING_DIRECTION_NONE, FALSE, 0.0f,
	                             lf_entity_manager_get_random(manager), &result);
	if (LF_IS_PLAYER(target))
		lf_player_tally_skill(LF_PLAYER(target), LF_SKILL_DODGING, 1);
	damage = 0;
	if (result.hit && result.damage > 0)
		damage = lf_entity_damage(target, result.damage,
		                          (weapon != NULL || lf_entity_get_kind(me) == LF_ENTITY_KIND_CLASS) ?
		                          LF_DAMAGE_SOURCE_MELEE : LF_DAMAGE_SOURCE_HAND_TO_HAND, me);
	g_signal_emit(self, signals[SIGNAL_ATTACKED], 0, target, damage, result.hit);
}

/* ------------------------------------------------------------------ */
/* Public                                                               */

/* the enemy's constructor makes one; the AI listens for hit frames */
LfEnemyAi *
lf_enemy_ai_new(LfEnemy *enemy)
{
	LfEnemyAi *self;

	g_return_val_if_fail(LF_IS_ENEMY(enemy), NULL);

	self = (LfEnemyAi *)g_object_new(LF_TYPE_ENEMY_AI, NULL);
	g_set_weak_pointer(&self->enemy, enemy);
	return self;
}

LfEnemyAiState
lf_enemy_ai_get_state(LfEnemyAi *self)
{
	g_return_val_if_fail(LF_IS_ENEMY_AI(self), LF_ENEMY_AI_STATE_IDLE);

	return self->state;
}

LfEntity *
lf_enemy_ai_get_target(LfEnemyAi *self)
{
	g_return_val_if_fail(LF_IS_ENEMY_AI(self), NULL);

	return self->target;
}

/* a forced target is known at once (DFU MakeEnemyHostileToAttacker) */
void
lf_enemy_ai_set_target(
	LfEnemyAi *self,
	LfEntity  *target
){
	g_return_if_fail(LF_IS_ENEMY_AI(self));
	g_return_if_fail(target == NULL || LF_IS_ENTITY(target));

	g_set_weak_pointer(&self->target, target);
	if (target != NULL) {
		lf_entity_get_position(target, self->last_known);
		self->has_last_known = TRUE;
		self->give_up = GIVE_UP_SECONDS;
	}
}

/*
 * lf_enemy_ai_respond_private:
 * A forced target with DFU's tripled GiveUpTimer: guards spawned out of
 * sight on the other side of a block would otherwise stand idle until
 * the player happened to walk into their senses.
 */
void
lf_enemy_ai_respond_private(
	LfEnemyAi *self,
	LfEntity  *target
){
	g_return_if_fail(LF_IS_ENEMY_AI(self));
	g_return_if_fail(LF_IS_ENTITY(target));

	lf_enemy_ai_set_target(self, target);
	self->detected = TRUE;
	self->give_up = GIVE_UP_SECONDS * 3.0f;
}

gboolean
lf_enemy_ai_is_moving(LfEnemyAi *self)
{
	g_return_val_if_fail(LF_IS_ENEMY_AI(self), FALSE);

	return self->moving;
}

/*
 * take_action:
 * DFU EnemyMotor.TakeAction for melee enemies: approach until within
 * the stop distance (classic: melee range), then on guard (enhanced:
 * strafe, back off when too close, retreat when the odds are bad), or
 * just face the target.
 */
static void
take_action(
	LfEnemyAi       *self,
	LfEntityManager *manager,
	gfloat           delta,
	gboolean         enhanced
){
	LfRandom *random;
	LfEntity *entity;
	gfloat destination[3];
	gfloat feet[3];
	gfloat speed;
	gfloat stop;
	gfloat distance;
	gboolean one_shot;

	entity = LF_ENTITY(self->enemy);
	random = lf_entity_manager_get_random(manager);
	lf_entity_get_position(entity, feet);

	speed = ((gfloat)lf_entity_get_attribute(entity, LF_ATTRIBUTE_SPEED) + WALK_BASE) * GLOBAL_SCALE;
	one_shot = lf_mobile_billboard_is_playing_one_shot(lf_enemy_get_billboard(self->enemy));
	if (one_shot && enhanced)
		speed /= ATTACK_SPEED_DIVISOR;
	stop = enhanced ? STOP_DISTANCE : LF_ENEMY_AI_MELEE_RANGE;

	/* the seen target, or where it was last seen or heard */
	if (self->in_sight)
		lf_entity_get_position(self->target, destination);
	else {
		destination[0] = self->last_known[0];
		destination[1] = self->last_known[1];
		destination[2] = self->last_known[2];
	}
	distance = self->in_sight ? self->distance : lf_entity_distance(feet, destination);

	/* the seducer does not act while transforming (OneShotPauseActionsWhilePlaying) */
	{
		LfMobileState animation;

		animation = lf_mobile_billboard_get_state(lf_enemy_get_billboard(self->enemy));
		if (animation == LF_MOBILE_STATE_SEDUCER_TRANSFORM1 ||
		    animation == LF_MOBILE_STATE_SEDUCER_TRANSFORM2)
			return;
	}

	if (self->move_in_timer <= 0.0f && self->detour_timer <= 0.0f)
		evaluate_move_in(self, random, enhanced);

	if (self->detour_timer > 0.0f) {
		attempt_move(self, manager, destination, speed, FALSE, FALSE, 0.0f, enhanced, delta);
	} else if ((!self->retreating && distance >= stop * 2.75f) ||
	           (distance > stop && self->move_in_for_attack)) {
		if (self->change_state_timer <= 0.0f || self->pursuing)
			attempt_move(self, manager, destination, speed, FALSE, FALSE, 0.0f, enhanced, delta);
		else if (!within_yaw(entity, destination, ATTACK_YAW_TOLERANCE))
			turn_towards(self, lf_entity_yaw_towards(feet, destination));
	} else if (enhanced && self->strafe_timer <= 0.0f) {
		strafe_decision(self, random, destination);
	} else if (self->do_strafe && self->strafe_timer > 0.0f && distance >= stop * 0.8f) {
		attempt_move(self, manager, destination, speed / 4.0f, FALSE, TRUE, distance, enhanced, delta);
	} else if (enhanced && self->in_sight &&
	           (distance < stop * 0.8f ||
	            (!self->move_in_for_attack && distance < stop * self->retreat_multiplier &&
	             (self->change_state_timer <= 0.0f || self->retreating)))) {
		if (self->change_state_timer <= 0.0f || self->retreating)
			attempt_move(self, manager, destination, speed / 2.0f, TRUE, FALSE, 0.0f, enhanced, delta);
	} else if (!within_yaw(entity, destination, ATTACK_YAW_TOLERANCE)) {
		turn_towards(self, lf_entity_yaw_towards(feet, destination));
	} else {
		set_change_state_timer(self, random, enhanced);
		self->pursuing = FALSE;
		self->retreating = FALSE;
	}
}

/*
 * lf_enemy_ai_update:
 * One step: timers, senses, the motor (gravity always applies to
 * walkers), the attack roll, the AI state, and the billboard's move/idle
 * choice and frames (whose hit frame lands the attack).
 */
void
lf_enemy_ai_update(
	LfEnemyAi       *self,
	LfEntityManager *manager,
	gfloat           delta
){
	g_autoptr(LfEnemyAi) hold = NULL;
	const LfMobileEnemy *definition;
	LfMobileBillboard *billboard;
	LfEntity *entity;
	gfloat before[3];
	gfloat after[3];
	gboolean enhanced;
	gboolean flies;

	g_return_if_fail(LF_IS_ENEMY_AI(self));
	g_return_if_fail(LF_IS_ENTITY_MANAGER(manager));

	if (self->enemy == NULL || !isfinite(delta) || delta <= 0.0f)
		return;
	hold = (LfEnemyAi *)g_object_ref(self);
	entity = LF_ENTITY(self->enemy);
	billboard = lf_enemy_get_billboard(self->enemy);
	definition = lf_enemy_get_definition(self->enemy);
	self->moving = FALSE;

	/* --- the dead only lie there --- */
	if (lf_entity_is_dead(entity)) {
		set_state(self, LF_ENEMY_AI_STATE_DEAD);
		g_clear_weak_pointer(&self->target);
		return;
	}

	/* hit frames reach the manager through the update in progress */
	g_set_weak_pointer(&self->manager, manager);
	if (self->attack_handler == 0)
		self->attack_handler = g_signal_connect_object(billboard, "attack-frame",
		                                               G_CALLBACK(on_attack_frame), self,
		                                               (GConnectFlags)0);

	/* --- timers --- */
	self->classic_timer += delta;
	self->classic_tick = self->classic_timer >= CLASSIC_INTERVAL;
	if (self->classic_tick)
		self->classic_timer = fmodf(self->classic_timer, CLASSIC_INTERVAL);
	self->melee_timer = MAX(self->melee_timer - delta, 0.0f);
	self->change_state_timer = MAX(self->change_state_timer - delta, 0.0f);
	self->move_in_timer = MAX(self->move_in_timer - delta, 0.0f);
	self->strafe_timer = MAX(self->strafe_timer - delta, 0.0f);
	self->detour_timer = MAX(self->detour_timer - delta, 0.0f);
	enhanced = config_bool(manager, "enhancements-enhanced-combat-ai");
	flies = can_fly(definition) || definition->behaviour == LF_MOBILE_BEHAVIOUR_AQUATIC ||
	        lf_effect_manager_has_flag(lf_entity_get_effects(entity),
	                                   LF_ENTITY_EFFECT_FLAGS_LEVITATING);

	/*
	 * --- paralysis (M5): DFU EnemyMotor/EnemyAttack return at once and
	 * freeze the animation; the enemy neither senses, moves nor attacks
	 */
	if (lf_effect_manager_has_flag(lf_entity_get_effects(entity),
	                               LF_ENTITY_EFFECT_FLAGS_PARALYZED)) {
		g_clear_weak_pointer(&self->manager);
		return;
	}

	/* --- senses --- */
	sense(self, manager, delta);
	if (self->target != NULL && !self->detected && self->give_up <= 0.0f) {
		g_clear_weak_pointer(&self->target);
		self->has_last_known = FALSE;
	}

	/* --- motor --- */
	lf_entity_get_position(entity, before);
	if (self->target != NULL && self->has_last_known)
		take_action(self, manager, delta, enhanced);
	if (!self->moving && !flies) {
		gfloat still[3];

		/* gravity and ground contact when standing */
		still[0] = 0.0f;
		still[1] = 0.0f;
		still[2] = 0.0f;
		move(self, manager, still, FALSE, delta);
	}
	lf_entity_get_position(entity, after);

	/* --- attack (M5, U5.3: a spell first when one fits) --- */
	if (!try_spell(self, manager))
		try_attack(self, manager);

	/* --- what it is doing --- */
	if (lf_entity_is_dead(entity))
		set_state(self, LF_ENEMY_AI_STATE_DEAD);
	else if (self->target == NULL)
		set_state(self, LF_ENEMY_AI_STATE_IDLE);
	else if (lf_mobile_billboard_get_state(billboard) == LF_MOBILE_STATE_PRIMARY_ATTACK)
		set_state(self, LF_ENEMY_AI_STATE_ATTACKING);
	else if (self->retreating && !self->move_in_for_attack)
		set_state(self, LF_ENEMY_AI_STATE_FLEEING);
	else if (!self->detected)
		set_state(self, LF_ENEMY_AI_STATE_SEARCHING);
	else
		set_state(self, LF_ENEMY_AI_STATE_PURSUING);

	/* --- the sprite: move or idle, then frames (the hit lands here) --- */
	lf_mobile_billboard_update(billboard, delta,
	                           self->moving || lf_entity_distance_xz(before, after) > 1e-4f);
	g_clear_weak_pointer(&self->manager);
}
