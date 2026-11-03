/*
 * lf-progression.c - skill advancement, levels, fatigue and encumbrance
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The player's progression rules of M4 (U4.3), ported from Daggerfall
 * Unity's PlayerEntity (Update's per-minute fatigue loss and jump
 * tallies, FixedUpdate's running tally, RaiseSkills, CheckForLevelUp,
 * the OnExhausted collapse), DaggerfallCharacterSheetWindow (the level
 * up: health roll and the bonus pool), FormulaHelper (recovery rates,
 * MaxEncumbrance) and the rest window's TickVitals.
 *
 * Skill advancement follows Daggerfall Unity: lf_player_tally_skill()
 * only counts a use (combat, movement, rests); skills rise and levels
 * follow in lf_player_raise_skills() (RaiseSkills, the tallies scaled by
 * the player's reflexes), which this file runs every six game hours and
 * after rests.  Every level the player gained becomes Daggerfall Unity's
 * level-up reward: a bonus pool of 4 .. 6 attribute points that stays
 * pending until the character sheet spends it, the "level-up" signal
 * that opens the sheet.
 *
 * Encumbrance slows the motor through its Speed attribute (the only
 * speed control the motor has): a scale below 1 picks the attribute
 * whose classic walking speed is that fraction of the player's own.
 * The attribute's floor (1) bounds the slowest walk at about two
 * thirds of an average character's walk.
 *
 * Portions ported from Daggerfall Unity (MIT License,
 * Copyright (C) 2009-2023 Daggerfall Workshop,
 * https://github.com/Interkarma/daggerfall-unity); see docs/licenses.org
 * and docs/entity/progression.org.
 */

#include "librefall.h"
#include "entity/lf-progression-private.h"

#include <math.h>
#include <string.h>

/* classic update interval (GameManager.classicUpdateInterval) times the
 * four classic updates FixedUpdate waits between running tallies */
#define RUNNING_TALLY_SECONDS (0.25)

/* PlayerSpeedChanger: dfWalkBase and the drag floor */
#define WALK_BASE (150.0)
#define DRAG_FLOOR (30)

/* the per-step speed scale above which no slowdown is applied */
#define SPEED_SCALE_EPSILON (1e-6)

/* most pending bonus points a save may carry (every attribute at 1) */
#define MAX_PENDING_POINTS (LF_ATTRIBUTE_COUNT * LF_FORMULAS_MAX_STAT_VALUE)

/* DFCareer.RapidHealingFlags */
#define RAPID_HEALING_IN_LIGHT    (1u)
#define RAPID_HEALING_IN_DARKNESS (2u)
#define RAPID_HEALING_ALWAYS      (4u)

enum {
	SIGNAL_LEVEL_UP,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

struct _LfProgression {
	GObject    parent_instance;

	LfConfig  *config;
	LfHookBus *hooks;
	LfPlayer  *player;          /* weak pointer */
	LfSession *session;         /* weak pointer: recovery context */
	gint       bonus_points;

	/* the last level turned into bonus points; -1 before a player */
	gint       known_level;

	/* classic minutes (lf_world_time_to_classic()) of the last skill
	 * check, of the last fatigue loss and of the last stealth tally;
	 * -1 until the first step sees the clock */
	gint64     last_check;
	gint64     last_minute;
	gint64     last_stealth;

	gdouble    run_timer;       /* running time towards the next tally */
	gboolean   jump_counted;    /* the current jump was tallied */

	/* M11 (U11.4): the rules applied to every player followed (set by
	 * LfMastery from the options and the character's save section), and
	 * the remastered level ups' per-attribute allowance still to spend */
	gboolean        softcap;
	LfLevelingMode  leveling;
	gint            allowance[LF_ATTRIBUTE_COUNT];
};

G_DEFINE_FINAL_TYPE(LfProgression, lf_progression, G_TYPE_OBJECT)

static void
lf_progression_dispose(GObject *object)
{
	LfProgression *self;

	self = LF_PROGRESSION(object);
	g_clear_weak_pointer(&self->player);
	g_clear_weak_pointer(&self->session);
	g_clear_object(&self->config);
	g_clear_object(&self->hooks);

	G_OBJECT_CLASS(lf_progression_parent_class)->dispose(object);
}

static void
lf_progression_class_init(LfProgressionClass *klass)
{
	G_OBJECT_CLASS(klass)->dispose = lf_progression_dispose;

	/* documented in lf-progression.h */
	signals[SIGNAL_LEVEL_UP] = g_signal_new("level-up",
		G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
		G_TYPE_NONE, 2, G_TYPE_INT, G_TYPE_INT);
}

/* forgets the clock markers and the movement counters */
static void
reset_timers(LfProgression *self)
{
	self->last_check = -1;
	self->last_minute = -1;
	self->last_stealth = -1;
	self->run_timer = 0.0;
	self->jump_counted = FALSE;
}

static void
lf_progression_init(LfProgression *self)
{
	self->player = NULL;
	self->session = NULL;
	self->bonus_points = 0;
	self->known_level = -1;
	self->softcap = FALSE;
	self->leveling = LF_LEVELING_MODE_CLASSIC;
	memset(self->allowance, 0, sizeof(self->allowance));
	reset_timers(self);
}

LfProgression *
lf_progression_new(
	LfConfig  *config,
	LfHookBus *hooks
){
	LfProgression *self;

	g_return_val_if_fail(LF_IS_CONFIG(config), NULL);
	g_return_val_if_fail(LF_IS_HOOK_BUS(hooks), NULL);

	self = (LfProgression *)g_object_new(LF_TYPE_PROGRESSION, NULL);
	self->config = (LfConfig *)g_object_ref(config);
	self->hooks = (LfHookBus *)g_object_ref(hooks);
	return self;
}

/*
 * lf_progression_set_player:
 * A new player starts with nothing pending: its current level is the
 * one already rewarded, the clock markers restart.  A load restores
 * the player first and this object's save section afterwards, so the
 * saved pending points survive.
 */
void
lf_progression_set_player(
	LfProgression *self,
	LfPlayer      *player
){
	g_return_if_fail(LF_IS_PROGRESSION(self));
	g_return_if_fail(player == NULL || LF_IS_PLAYER(player));

	g_set_weak_pointer(&self->player, player);
	self->bonus_points = 0;
	self->known_level = player != NULL ? lf_entity_get_level(LF_ENTITY(player)) : -1;
	memset(self->allowance, 0, sizeof(self->allowance));
	reset_timers(self);
	/* M11: the rules follow the progression, not the player object */
	if (player != NULL) {
		lf_player_set_softcap(player, self->softcap);
		lf_player_set_leveling(player, self->leveling);
	}
}

LfPlayer *
lf_progression_get_player(LfProgression *self)
{
	g_return_val_if_fail(LF_IS_PROGRESSION(self), NULL);

	return self->player;
}

void
lf_progression_set_session_private(
	LfProgression *self,
	LfSession     *session
){
	g_return_if_fail(LF_IS_PROGRESSION(self));

	if (self->session != session)
		g_set_weak_pointer(&self->session, session);
}

/* ------------------------------------------------------------------ */
/* helpers                                                              */

/* GameManager.AreEnemiesNearby: a living hostile enemy within @range */
gboolean
lf_progression_enemy_near(
	LfSession *session,
	gdouble    range
){
	LfEntityManager *entities;
	gfloat feet[3];
	guint count;
	guint i;

	if (session == NULL || lf_session_get_player(session) == NULL)
		return FALSE;
	entities = lf_session_get_entities(session);
	if (entities == NULL)
		return FALSE;
	lf_session_get_player_position(session, feet);
	count = lf_entity_manager_get_count(entities);
	for (i = 0; i < count; i++) {
		LfEntity *entity;
		gfloat at[3];
		gdouble dx;
		gdouble dy;
		gdouble dz;

		entity = lf_entity_manager_get_entity(entities, i);
		if (entity == NULL || !LF_IS_ENEMY(entity) || lf_entity_is_dead(entity) ||
		    !lf_enemy_is_hostile(LF_ENEMY(entity)))
			continue;
		lf_entity_get_position(entity, at);
		dx = (gdouble)(at[0] - feet[0]);
		dy = (gdouble)(at[1] - feet[1]);
		dz = (gdouble)(at[2] - feet[2]);
		if (dx * dx + dy * dy + dz * dz <= range * range)
			return TRUE;
	}
	return FALSE;
}

/*
 * remastered_bonus:
 * M11 (U11.4): the remastered level up's bonus, applied at once: every
 * attribute takes a point for every LF_REMASTERED_GAINS_PER_BONUS
 * points the skills it governs gained since the last level (at most
 * LF_REMASTERED_MAX_BONUS), up to the attribute maximum.  The gains
 * start again from 0.
 */
static void
remastered_bonus(LfProgression *self)
{
	gint gains[LF_ATTRIBUTE_COUNT];
	LfEntity *entity;
	gint i;

	entity = LF_ENTITY(self->player);
	lf_player_take_attribute_gains(self->player, gains);
	for (i = 0; i < LF_ATTRIBUTE_COUNT; i++) {
		gint bonus;
		gint value;

		bonus = lf_remastered_attribute_bonus(gains[i]);
		if (bonus <= 0)
			continue;
		value = lf_entity_get_permanent_attribute(entity, (LfAttribute)i);
		lf_entity_set_permanent_attribute(entity, (LfAttribute)i,
		                                  MIN(value + bonus, LF_FORMULAS_MAX_STAT_VALUE));
		g_debug("progression: remastered bonus %s +%d", lf_enum_to_nick(LF_TYPE_ATTRIBUTE, i),
		        bonus);
	}
}

/*
 * sync_levels:
 * Every level the player gained since the last look becomes one level
 * up in Daggerfall Unity's sense: a bonus pool roll added to the
 * pending points and the "level-up" signal.  The health roll and
 * %LF_HOOK_LEVEL_UP already happened in lf_player_raise_skills().  A
 * player whose level went down (a load of an older state) is simply
 * followed.
 */
static gboolean
sync_levels(
	LfProgression *self,
	LfRandom      *random
){
	gint level;
	gboolean leveled;

	if (self->player == NULL)
		return FALSE;
	level = lf_entity_get_level(LF_ENTITY(self->player));
	if (self->known_level < 0 || level < self->known_level) {
		self->known_level = level;
		return FALSE;
	}

	leveled = FALSE;
	if (self->leveling == LF_LEVELING_MODE_REMASTERED && self->known_level < level)
		remastered_bonus(self);
	while (self->known_level < level) {
		self->known_level++;
		if (self->leveling == LF_LEVELING_MODE_REMASTERED) {
			gint i;

			/* M11: a remastered level's points, at most five to each attribute */
			self->bonus_points = MIN(self->bonus_points + LF_REMASTERED_LEVEL_POINTS,
			                         MAX_PENDING_POINTS);
			for (i = 0; i < LF_ATTRIBUTE_COUNT; i++)
				self->allowance[i] = MIN(self->allowance[i] + LF_REMASTERED_MAX_PER_ATTRIBUTE,
				                         LF_FORMULAS_MAX_STAT_VALUE);
		} else {
			self->bonus_points = MIN(self->bonus_points + lf_formulas_bonus_pool(random),
			                         MAX_PENDING_POINTS);
		}
		leveled = TRUE;
		g_debug("progression: level %d, %d bonus points pending", self->known_level,
		        self->bonus_points);
		g_signal_emit(self, signals[SIGNAL_LEVEL_UP], 0, self->known_level, self->bonus_points);
	}
	return leveled;
}

/* the session's clock in classic minutes, -1 without one */
static gint64
clock_minutes(LfSession *session)
{
	LfWorldTime *clock;

	clock = session != NULL ? lf_session_get_world_time(session) : NULL;
	return clock != NULL ? (gint64)lf_world_time_to_classic(clock) : -1;
}

/* PlayerSpeedChanger.GetWalkSpeed without the unit ratio */
static gdouble
walk_units(gint speed)
{
	gdouble drag;

	drag = 0.5 * (100.0 - (gdouble)MAX(speed, DRAG_FLOOR));
	return (gdouble)speed + WALK_BASE - drag;
}

/*
 * speed_attribute_for:
 * The Speed attribute whose walking speed is @scale times the walking
 * speed of @speed: GetWalkSpeed is (1.5 a + 100) for a >= 30 and
 * (a + 115) below, both increasing, so the inverse is piecewise linear.
 */
static gint
speed_attribute_for(
	gint    speed,
	gdouble scale
){
	gdouble target;
	gdouble attribute;

	speed = CLAMP(speed, 1, LF_FORMULAS_MAX_STAT_VALUE);
	if (scale >= 1.0 - SPEED_SCALE_EPSILON)
		return speed;
	target = MAX(scale, 0.0) * walk_units(speed);
	if (target >= walk_units(DRAG_FLOOR))
		attribute = (target - (WALK_BASE - 50.0)) / 1.5;
	else
		attribute = target - (WALK_BASE - 0.5 * (100.0 - (gdouble)DRAG_FLOOR));
	return CLAMP((gint)floor(attribute + 0.5), 1, LF_FORMULAS_MAX_STAT_VALUE);
}

/* the motor's Speed attribute follows the player's live Speed and the scale */
static void
apply_speed(
	LfProgression *self,
	LfSession     *session
){
	LfPlayerMotor *motor;
	gint attribute;

	motor = lf_session_get_player_motor(session);
	if (motor == NULL || self->player == NULL)
		return;
	attribute = speed_attribute_for(lf_entity_get_attribute(LF_ENTITY(self->player),
	                                                        LF_ATTRIBUTE_SPEED),
	                                lf_progression_get_speed_scale(self));
	if (lf_player_motor_get_speed_attribute(motor) != attribute)
		lf_player_motor_set_speed_attribute(motor, attribute);
}

/* a skill use (DFU TallySkill: it rises at the next skill check) */
static void
tally(
	LfProgression *self,
	LfSkill        skill
){
	if (self->player != NULL)
		lf_player_tally_skill(self->player, skill, 1);
}

/* subtracts fatigue (god mode keeps it full, PlayerEntity.SetFatigue) */
static void
drain_fatigue(
	LfProgression *self,
	gint           base_loss
){
	LfEntity *entity;
	LfCareer *career;

	if (self->player == NULL || lf_player_get_god_mode(self->player))
		return;
	entity = LF_ENTITY(self->player);
	career = lf_entity_get_career(entity);
	lf_entity_set_fatigue(entity, lf_entity_get_fatigue(entity) -
	                      lf_formulas_fatigue_loss(base_loss,
	                                               career != NULL && career->athleticism,
	                                               FALSE));
}

/*
 * collapse:
 * PlayerEntity_OnExhausted: with no enemy near the player drops to the
 * ground, an hour passes and the vitals recover as for an hour of rest;
 * with enemies near the collapse is fatal.
 */
static void
collapse(
	LfProgression *self,
	LfSession     *session
){
	LfWorldTime *clock;

	if (self->player == NULL || lf_entity_is_dead(LF_ENTITY(self->player)))
		return;
	if (lf_progression_enemy_near(session, LF_REST_ENEMY_RANGE)) {
		lf_session_post_message(session, "You collapse from exhaustion with enemies about.");
		if (!lf_player_get_god_mode(self->player))
			lf_entity_die(LF_ENTITY(self->player), NULL);
		return;
	}
	lf_session_post_message(session, "You collapse from exhaustion and lose an hour.");
	clock = lf_session_get_world_time(session);
	if (clock != NULL)
		lf_world_time_raise_time(clock, 3600.0);
	lf_progression_recover(self, 60, TRUE);
	/* the hour does not count as running fatigue or a missed minute */
	self->last_minute = clock_minutes(session);
}

/* RaiseSkills: the skills whose tallies are due, the level, the reward */
static gboolean
raise_skills(
	LfProgression *self,
	LfRandom      *random
){
	if (self->player == NULL)
		return FALSE;
	lf_player_raise_skills(self->player, random);
	return sync_levels(self, random);
}

/* ------------------------------------------------------------------ */
/* stepping                                                             */

/*
 * lf_progression_step:
 * In order: level ups other code made this tick, movement tallies
 * (running every RUNNING_TALLY_SECONDS of running, one jump per jump),
 * the per-minute fatigue loss and stealth tally, exhaustion, the
 * periodic skill check, the motor's speed.
 */
void
lf_progression_step(
	LfProgression *self,
	LfSession     *session,
	gdouble        dt
){
	LfPlayerMotor *motor;
	LfRandom *random;
	LfMotorState state;
	gint64 minute;

	g_return_if_fail(LF_IS_PROGRESSION(self));
	g_return_if_fail(LF_IS_SESSION(session));

	lf_progression_set_session_private(self, session);
	if (self->player == NULL || lf_entity_is_dead(LF_ENTITY(self->player)))
		return;
	if (lf_session_get_rest(session) != NULL && lf_rest_is_resting(lf_session_get_rest(session)))
		return;
	random = lf_session_get_random(session);
	motor = lf_session_get_player_motor(session);
	if (random == NULL)
		return;
	if (!isfinite(dt) || dt < 0.0)
		dt = 0.0;

	/* --- level ups other code made since the last tick --- */
	sync_levels(self, random);

	/* --- movement tallies (FixedUpdate, Update's jump check) --- */
	state = motor != NULL ? lf_player_motor_get_state(motor) : LF_MOTOR_STATE_IDLE;
	if (state == LF_MOTOR_STATE_RUN) {
		self->run_timer += dt;
		while (self->run_timer >= RUNNING_TALLY_SECONDS) {
			self->run_timer -= RUNNING_TALLY_SECONDS;
			tally(self, LF_SKILL_RUNNING);
		}
	}
	if (state == LF_MOTOR_STATE_JUMP) {
		if (!self->jump_counted) {
			self->jump_counted = TRUE;
			drain_fatigue(self, LF_FORMULAS_FATIGUE_LOSS_JUMPING);
			tally(self, LF_SKILL_JUMPING);
		}
	} else {
		self->jump_counted = FALSE;
	}

	/* --- per game minute: fatigue loss, stealth --- */
	minute = clock_minutes(session);
	if (minute >= 0) {
		if (self->last_minute < 0 || minute < self->last_minute) {
			/* first look or the clock went back (a load): resync */
			self->last_minute = minute;
		} else if (minute != self->last_minute) {
			self->last_minute = minute;
			drain_fatigue(self, state == LF_MOTOR_STATE_RUN ? LF_FORMULAS_FATIGUE_LOSS_RUNNING
			                                                : LF_FORMULAS_FATIGUE_LOSS_DEFAULT);
			/* EnemySenses: one stealth use per minute an enemy looks for a sneaking player.
			 * The option on tallies while sneaking even with no enemy near. */
			if (minute != self->last_stealth &&
			    state == LF_MOTOR_STATE_SNEAK &&
			    lf_thief_gear_should_train_stealth(session, TRUE,
			                                       lf_progression_enemy_near(session,
			                                                                 LF_REST_ENEMY_RANGE))) {
				self->last_stealth = minute;
				tally(self, LF_SKILL_STEALTH);
			}
		}
	}

	/* --- exhaustion --- */
	/* (god mode keeps fatigue full, PlayerEntity.SetFatigue: a drain the
	 * drain above does not guard, a disease's, is put back, never a
	 * collapse; a brain run in god mode lost an hour every few frames,
	 * 289 days in ten minutes of play) */
	if (self->player != NULL && lf_entity_get_fatigue(LF_ENTITY(self->player)) <= 0 &&
	    lf_player_get_god_mode(self->player))
		lf_entity_set_fatigue(LF_ENTITY(self->player), lf_entity_get_max_fatigue(LF_ENTITY(self->player)));
	else if (self->player != NULL && lf_entity_get_fatigue(LF_ENTITY(self->player)) <= 0)
		collapse(self, session);
	if (self->player == NULL || lf_entity_is_dead(LF_ENTITY(self->player)))
		return;

	/* --- the periodic skill check --- */
	minute = clock_minutes(session);
	if (minute >= 0) {
		if (self->last_check < 0 || minute < self->last_check) {
			self->last_check = minute;
		} else if (minute - self->last_check >= LF_PROGRESSION_SKILL_CHECK_MINUTES) {
			self->last_check = minute;
			raise_skills(self, random);
		}
	}
	sync_levels(self, random);

	/* --- encumbrance and exhaustion slow the motor --- */
	apply_speed(self, session);
}

/*
 * lf_progression_check_skills:
 * Ungated: scripts and tests call it directly; the step and rests gate
 * it by time.
 */
gboolean
lf_progression_check_skills(
	LfProgression *self,
	LfRandom      *random
){
	g_return_val_if_fail(LF_IS_PROGRESSION(self), FALSE);
	g_return_val_if_fail(LF_IS_RANDOM(random), FALSE);

	return raise_skills(self, random);
}

gboolean
lf_progression_rest_check_private(
	LfProgression *self,
	LfSession     *session
){
	LfRandom *random;
	gint64 minute;
	gboolean leveled;

	g_return_val_if_fail(LF_IS_PROGRESSION(self), FALSE);
	g_return_val_if_fail(LF_IS_SESSION(session), FALSE);

	random = lf_session_get_random(session);
	if (random == NULL)
		return FALSE;
	leveled = sync_levels(self, random);
	minute = clock_minutes(session);
	if (minute >= 0 &&
	    (self->last_check < 0 || minute - self->last_check > LF_PROGRESSION_SKILL_CHECK_MINUTES)) {
		self->last_check = minute;
		leveled = raise_skills(self, random) || leveled;
	}
	/* the rest's hours are not a fatigue minute of their own */
	if (minute >= 0)
		self->last_minute = minute;
	return leveled;
}

gint
lf_progression_get_bonus_points(LfProgression *self)
{
	g_return_val_if_fail(LF_IS_PROGRESSION(self), 0);

	return self->bonus_points;
}

/*
 * lf_progression_add_bonus_points:
 * Capped at the largest pool a save may hold (MAX_PENDING_POINTS).
 */
gint
lf_progression_add_bonus_points(
	LfProgression *self,
	gint           points
){
	g_return_val_if_fail(LF_IS_PROGRESSION(self), 0);

	if (points > 0)
		self->bonus_points = MIN(self->bonus_points + points, MAX_PENDING_POINTS);
	return self->bonus_points;
}

/*
 * lf_progression_spend_bonus_points:
 * Validate everything, then apply.  When every attribute is at the
 * maximum afterwards the rest of the pool is dropped, as the character
 * sheet lets the player leave then (StatsRollout.WorkingStats.IsAllMax).
 */
gboolean
lf_progression_spend_bonus_points(
	LfProgression  *self,
	const gint     *deltas,
	GError        **error
){
	LfEntity *entity;
	gboolean all_max;
	gint sum;
	gint i;

	g_return_val_if_fail(LF_IS_PROGRESSION(self), FALSE);
	g_return_val_if_fail(deltas != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (self->player == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "bonus points: there is no player");
		return FALSE;
	}
	entity = LF_ENTITY(self->player);

	/* --- validate --- */
	sum = 0;
	for (i = 0; i < LF_ATTRIBUTE_COUNT; i++) {
		gint value;

		if (deltas[i] < 0) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "bonus points: %s: negative points (%d)",
			            lf_enum_to_nick(LF_TYPE_ATTRIBUTE, i), deltas[i]);
			return FALSE;
		}
		value = lf_entity_get_permanent_attribute(entity, (LfAttribute)i);
		if (self->leveling == LF_LEVELING_MODE_REMASTERED && deltas[i] > self->allowance[i]) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "bonus points: %s may take %d more this level (%d asked)",
			            lf_enum_to_nick(LF_TYPE_ATTRIBUTE, i), self->allowance[i], deltas[i]);
			return FALSE;
		}
		if (deltas[i] > LF_FORMULAS_MAX_STAT_VALUE - value) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "bonus points: %s would pass %d (%d + %d)",
			            lf_enum_to_nick(LF_TYPE_ATTRIBUTE, i), LF_FORMULAS_MAX_STAT_VALUE,
			            value, deltas[i]);
			return FALSE;
		}
		sum += deltas[i];
	}
	if (sum > self->bonus_points) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "bonus points: %d spent, %d pending", sum, self->bonus_points);
		return FALSE;
	}

	/* --- apply --- */
	all_max = TRUE;
	for (i = 0; i < LF_ATTRIBUTE_COUNT; i++) {
		gint value;

		value = lf_entity_get_permanent_attribute(entity, (LfAttribute)i) + deltas[i];
		lf_entity_set_permanent_attribute(entity, (LfAttribute)i, value);
		self->allowance[i] = MAX(self->allowance[i] - deltas[i], 0);
		if (value < LF_FORMULAS_MAX_STAT_VALUE)
			all_max = FALSE;
	}
	self->bonus_points = all_max ? 0 : self->bonus_points - sum;
	/* a remastered pool left with nowhere to go (every allowance spent
	 * or at the maximum) is dropped as a classic one at all maxima */
	if (self->leveling == LF_LEVELING_MODE_REMASTERED) {
		gboolean room;

		room = FALSE;
		for (i = 0; i < LF_ATTRIBUTE_COUNT; i++) {
			if (self->allowance[i] > 0 &&
			    lf_entity_get_permanent_attribute(entity, (LfAttribute)i) <
			    LF_FORMULAS_MAX_STAT_VALUE)
				room = TRUE;
		}
		if (!room)
			self->bonus_points = 0;
		if (self->bonus_points == 0)
			memset(self->allowance, 0, sizeof(self->allowance));
	}
	return TRUE;
}

/* carried weight over FormulaHelper.MaxEncumbrance(live Strength) */
gdouble
lf_progression_get_encumbrance_ratio(LfProgression *self)
{
	gint capacity;

	g_return_val_if_fail(LF_IS_PROGRESSION(self), 0.0);

	if (self->player == NULL)
		return 0.0;
	/* computed once: the formula runs mods' hooks (U8.7) */
	capacity = lf_formulas_max_encumbrance(lf_entity_get_attribute(LF_ENTITY(self->player),
	                                                               LF_ATTRIBUTE_STRENGTH));
	capacity = MAX(capacity, 1);
	return lf_player_get_encumbrance(self->player) / (gdouble)capacity;
}

/*
 * lf_progression_get_speed_scale:
 * Within the carrying capacity the player moves freely (Daggerfall
 * Unity has no slowdown there); over it the speed falls linearly and
 * reaches 0 at twice the capacity.  An exhausted (0 fatigue) or dead
 * player cannot move.
 */
gdouble
lf_progression_get_speed_scale(LfProgression *self)
{
	gdouble ratio;

	g_return_val_if_fail(LF_IS_PROGRESSION(self), 1.0);

	if (self->player == NULL)
		return 1.0;
	if (lf_entity_is_dead(LF_ENTITY(self->player)) ||
	    lf_entity_get_fatigue(LF_ENTITY(self->player)) <= 0)
		return 0.0;
	ratio = lf_progression_get_encumbrance_ratio(self);
	if (ratio <= 1.0)
		return 1.0;
	return CLAMP(2.0 - ratio, 0.0, 1.0);
}

/*
 * lf_progression_recover:
 * TickVitals per hour of rest, pro rata for other spans: health by
 * CalculateHealthRecoveryRate (rapid healing as the career's flags say:
 * always, in daylight outside, or in darkness), fatigue by an eighth
 * of the maximum, spell points by an eighth unless the career does not
 * regenerate them; one Medical use per full hour.
 */
void
lf_progression_recover(
	LfProgression *self,
	gint           minutes,
	gboolean       resting
){
	LfEntity *entity;
	LfCareer *career;
	gboolean rapid;
	gboolean day_outside;
	gint health_rate;
	gint fatigue_rate;
	gint magicka_rate;
	gint hours;
	gint i;

	g_return_if_fail(LF_IS_PROGRESSION(self));

	if (!resting || minutes <= 0 || self->player == NULL ||
	    lf_entity_is_dead(LF_ENTITY(self->player)))
		return;
	entity = LF_ENTITY(self->player);
	career = lf_entity_get_career(entity);

	/* --- rapid healing --- */
	day_outside = FALSE;
	if (self->session != NULL) {
		LfWorldTime *clock;
		LfWorld *world;

		clock = lf_session_get_world_time(self->session);
		world = lf_session_get_world(self->session);
		day_outside = clock != NULL && lf_world_time_is_day(clock) &&
		              (world == NULL || lf_world_get_space(world) == LF_SPACE_EXTERIOR);
	}
	rapid = FALSE;
	if (career != NULL) {
		if ((career->rapid_healing & RAPID_HEALING_ALWAYS) != 0)
			rapid = TRUE;
		else if (day_outside)
			rapid = (career->rapid_healing & RAPID_HEALING_IN_LIGHT) != 0;
		else
			rapid = (career->rapid_healing & RAPID_HEALING_IN_DARKNESS) != 0;
	}

	/* --- the hourly rates, pro rata --- */
	health_rate = lf_formulas_health_recovery_rate(lf_entity_get_skill(entity, LF_SKILL_MEDICAL),
	                                               lf_entity_get_attribute(entity,
	                                                                       LF_ATTRIBUTE_ENDURANCE),
	                                               lf_entity_get_max_health(entity), rapid);
	fatigue_rate = lf_formulas_fatigue_recovery_rate(lf_entity_get_max_fatigue(entity));
	magicka_rate = lf_formulas_spell_point_recovery_rate(lf_entity_get_max_magicka(entity),
	                                                     career != NULL &&
	                                                     career->no_regen_spell_points);
	if (minutes != 60) {
		health_rate = MAX((gint)(((gint64)health_rate * minutes) / 60), 1);
		fatigue_rate = MAX((gint)(((gint64)fatigue_rate * minutes) / 60), 1);
		if (magicka_rate > 0)
			magicka_rate = MAX((gint)(((gint64)magicka_rate * minutes) / 60), 1);
	}
	lf_entity_set_health(entity, MIN(lf_entity_get_health(entity) + health_rate,
	                                 lf_entity_get_max_health(entity)));
	lf_entity_set_fatigue(entity, lf_entity_get_fatigue(entity) + fatigue_rate);
	lf_entity_set_magicka(entity, lf_entity_get_magicka(entity) + magicka_rate);

	/* --- Medical: one use per hour of rest --- */
	hours = minutes / 60;
	for (i = 0; i < hours; i++)
		tally(self, LF_SKILL_MEDICAL);
}

/* ------------------------------------------------------------------ */
/* M11 (U11.4): the softcap and the leveling mode                       */

void
lf_progression_set_softcap(
	LfProgression *self,
	gboolean       softcap
){
	g_return_if_fail(LF_IS_PROGRESSION(self));

	self->softcap = softcap;
	if (self->player != NULL)
		lf_player_set_softcap(self->player, softcap);
}

gboolean
lf_progression_get_softcap(LfProgression *self)
{
	g_return_val_if_fail(LF_IS_PROGRESSION(self), FALSE);

	return self->softcap;
}

void
lf_progression_set_leveling(
	LfProgression  *self,
	LfLevelingMode  mode
){
	g_return_if_fail(LF_IS_PROGRESSION(self));
	g_return_if_fail(mode == LF_LEVELING_MODE_CLASSIC || mode == LF_LEVELING_MODE_REMASTERED);

	if (self->leveling != mode)
		memset(self->allowance, 0, sizeof(self->allowance));
	self->leveling = mode;
	if (self->player != NULL)
		lf_player_set_leveling(self->player, mode);
}

LfLevelingMode
lf_progression_get_leveling(LfProgression *self)
{
	g_return_val_if_fail(LF_IS_PROGRESSION(self), LF_LEVELING_MODE_CLASSIC);

	return self->leveling;
}

gint
lf_progression_get_attribute_allowance(
	LfProgression *self,
	LfAttribute    attribute
){
	g_return_val_if_fail(LF_IS_PROGRESSION(self), 0);
	g_return_val_if_fail((guint)attribute < LF_ATTRIBUTE_COUNT, 0);

	if (self->leveling != LF_LEVELING_MODE_REMASTERED)
		return self->bonus_points;
	return self->allowance[attribute];
}

void
lf_progression_set_attribute_allowance(
	LfProgression *self,
	LfAttribute    attribute,
	gint           points
){
	g_return_if_fail(LF_IS_PROGRESSION(self));
	g_return_if_fail((guint)attribute < LF_ATTRIBUTE_COUNT);

	self->allowance[attribute] = CLAMP(points, 0, LF_FORMULAS_MAX_STAT_VALUE);
}

/* ------------------------------------------------------------------ */
/* save state                                                           */

GVariant *
lf_progression_save_state(LfProgression *self)
{
	GVariantDict dict;

	g_return_val_if_fail(LF_IS_PROGRESSION(self), NULL);

	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "bonus-points", "i", self->bonus_points);
	g_variant_dict_insert(&dict, "known-level", "i", self->known_level);
	g_variant_dict_insert(&dict, "last-check", "x", self->last_check);
	g_variant_dict_insert(&dict, "run-timer", "d", self->run_timer);
	return g_variant_ref_sink(g_variant_dict_end(&dict));
}

/* an optional typed entry: absent keeps @fallback, a wrong type fails */
static gboolean
lookup_optional(
	GVariant            *state,
	const gchar         *key,
	const GVariantType  *type,
	GVariant           **out,
	GError             **error
){
	g_autoptr(GVariant) value = NULL;
	g_autofree gchar *expected = NULL;

	*out = NULL;
	value = g_variant_lookup_value(state, key, NULL);
	if (value == NULL)
		return TRUE;
	if (!g_variant_is_of_type(value, type)) {
		expected = g_variant_type_dup_string(type);
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "progression state: \"%s\" is %s, expected %s", key,
		            g_variant_get_type_string(value), expected);
		return FALSE;
	}
	*out = (GVariant *)g_steal_pointer(&value);
	return TRUE;
}

/*
 * lf_progression_restore_state:
 * Every key is optional (the M4 contract's empty states load as "no
 * pending points"); present keys must have their type and range.
 */
gboolean
lf_progression_restore_state(
	LfProgression  *self,
	GVariant       *state,
	GError        **error
){
	g_autoptr(GVariant) points_v = NULL;
	g_autoptr(GVariant) level_v = NULL;
	g_autoptr(GVariant) check_v = NULL;
	g_autoptr(GVariant) timer_v = NULL;
	gint points;
	gint level;
	gint64 check;
	gdouble timer;

	g_return_val_if_fail(LF_IS_PROGRESSION(self), FALSE);
	g_return_val_if_fail(state != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "progression state: expected a{sv}, got %s",
		            g_variant_get_type_string(state));
		return FALSE;
	}

	/* --- validate --- */
	if (!lookup_optional(state, "bonus-points", G_VARIANT_TYPE_INT32, &points_v, error) ||
	    !lookup_optional(state, "known-level", G_VARIANT_TYPE_INT32, &level_v, error) ||
	    !lookup_optional(state, "last-check", G_VARIANT_TYPE_INT64, &check_v, error) ||
	    !lookup_optional(state, "run-timer", G_VARIANT_TYPE_DOUBLE, &timer_v, error))
		return FALSE;
	points = points_v != NULL ? g_variant_get_int32(points_v) : 0;
	level = level_v != NULL ? g_variant_get_int32(level_v) : -1;
	check = check_v != NULL ? g_variant_get_int64(check_v) : -1;
	timer = timer_v != NULL ? g_variant_get_double(timer_v) : 0.0;
	if (points < 0 || points > MAX_PENDING_POINTS) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "progression state: %d bonus points out of range", points);
		return FALSE;
	}
	if (level < -1) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "progression state: level %d out of range", level);
		return FALSE;
	}
	if (check < -1) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "progression state: skill check time %" G_GINT64_FORMAT " out of range",
		            check);
		return FALSE;
	}
	if (!isfinite(timer) || timer < 0.0 || timer > RUNNING_TALLY_SECONDS) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "progression state: running timer %g out of range", timer);
		return FALSE;
	}

	/* --- apply --- */
	reset_timers(self);
	self->bonus_points = points;
	self->known_level = level;
	self->last_check = check;
	self->run_timer = timer;
	if (self->known_level < 0 && self->player != NULL)
		self->known_level = lf_entity_get_level(LF_ENTITY(self->player));
	return TRUE;
}
