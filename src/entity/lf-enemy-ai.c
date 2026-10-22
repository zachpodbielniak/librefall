/*
 * lf-enemy-ai.c - enemy senses, movement and attacks
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Ports Daggerfall Unity's EnemySenses, EnemyMotor, EnemyAttack and
 * EnemySounds (MIT):
 *
 *   senses   WouldBeSpawnedInClassic (the classic spawn boxes), the
 *            GetTargets priorities (seen +10, an enemy without a target
 *            +5, distance 30 - d) every five system-timer ticks with the
 *            infighting and ally rules, CanSeeTarget (range, field of
 *            view, eye-to-eye ray; a door in the way is remembered),
 *            CanHearTarget (blocked by static geometry only), the
 *            illusion block, StealthCheck (once per game minute, the
 *            player's Stealth against the distance), the last known
 *            and predicted positions (PredictNextTargetPos with enhanced
 *            combat AI), language pacification on the first encounter;
 *   motor    knock-back, gravity and falling, the give-up timer,
 *            bashing locked doors, TakeAction (ranged attacks, touch
 *            spells, approach / strafe / back off / retreat),
 *            GetDestination (the target when the way is clear, else a
 *            walk-grid path (librefall), else DFU's search along the
 *            target's last direction), AttemptMove with the enhanced
 *            pitch rules, ObstacleCheck, FallCheck and FindDetour,
 *            WaterMove, flyers keeping off the floor, fall damage and
 *            opening doors;
 *   attack   FixedUpdate's Speed roll with the melee timer, MeleeAnimation
 *            and MeleeDamage (blood, knock-back, hit, parry and miss
 *            sounds, combat voices against other enemies), bows
 *            (ShootBow: an arrow the AI flies itself, BowDamage on
 *            impact);
 *   sounds   attract sounds (bark or move every 3 .. 9 s within 16 m,
 *            muffled behind walls), attack sounds, combat voices.
 *
 * Everything advances from lf_enemy_ai_update()'s delta and draws its
 * randomness from the entity manager's LfRandom: deterministic for a
 * given seed and sequence of updates.
 *
 * Portions ported from Daggerfall Unity (MIT License,
 * Copyright (C) 2009-2023 Daggerfall Workshop); see docs/licenses.org
 * and docs/entity/ai.org.
 */

#include "librefall.h"
#include "items/lf-items-private.h"
#include "entity/lf-entity-private.h"
#include "entity/lf-nav-grid.h"
#include "combat/lf-casting-private.h"
#include "combat/lf-combat-private.h"
#include "entity/lf-enemy-tactics-private.h"

#include <math.h>
#include <string.h>

/* DFU GameManager.classicUpdateInterval: classic decisions run at 16 Hz */
#define CLASSIC_INTERVAL (0.0625f)

/* DFU EnemySenses systemTimerUpdatesDivisor: GetTargets every 5 ticks */
#define SYSTEM_TIMER_TICK    (0.0549254f)
#define TARGET_UPDATE_TICKS  (5.0f)

/* DFU EnemyMotor: stop distance (enhanced AI), attack speed divisor */
#define STOP_DISTANCE         (1.7f)
#define ATTACK_SPEED_DIVISOR  (2.0f)

/* DFU EnemyAttack.ClassicMeleeDistanceVsAI */
#define CLASSIC_MELEE_VS_AI (1.5f)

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

/* DFU GiveUpTimer and lastHadLOSTimer: 200 classic updates */
#define GIVE_UP_TICKS (200)

/* DFU EnemySenses predictionInterval */
#define PREDICTION_INTERVAL (0.0625f)

/* DFU PlayerSpeedChanger.dfWalkBase, MeshReader.GlobalScale and the
 * classic-to-Unity speed ratio of the knock-back formulas */
#define WALK_BASE      (150.0f)

/* M17: a commanded run is this much faster than the pursuit's pace */
#define COMMAND_RUN_SCALE (1.35f)
#define GLOBAL_SCALE   (0.025f)
#define SPEED_RATIO    (3.95f)

/* gravity of walking enemies (as the player motor's) */
#define GRAVITY (20.0f)

/* DFU slow falling: a steady 1 m/s */
#define SLOW_FALL_SPEED (1.0f)

/* tall sprites crouch through doors (DFU doorCrouchingHeight) */
#define DOOR_CROUCH_HEIGHT (1.65f)

/* climbable step and walkable slope (as the player motor's) */
#define STEP_HEIGHT (0.4f)
#define MAX_SLOPE   (45.0f)

/* DFU FindDetour: seconds a detour is followed, a reset after 2 s free,
 * and 5 s per clockwise / counter-clockwise preference */
#define DETOUR_TIME       (0.75f)
#define DETOUR_RESET      (2.0f)
#define DETOUR_PREFERENCE (5.0f)

/* lowest Speed used for the attack roll (DFU speedFloor) */
#define SPEED_FLOOR (8)

/* DFU ApplyFallDamage: 5 m are free, then 5 health per metre */
#define FALL_THRESHOLD (5.0f)
#define FALL_HP_PER_M  (5.0f)

/* DFU EnemySounds: attract radius and delays, the muffled volume */
#define ATTRACT_RADIUS    (16.0f)
#define ATTRACT_MIN_DELAY (3)
#define ATTRACT_MAX_DELAY (9)
#define MUFFLED_VOLUME    (0.25f)

/* DFU EnemyAttack / DaggerfallMissile arrow sphere radius */
#define ARROW_RADIUS (0.15f)

/* walk-grid paths: replanning, arrival, stuck detection */
#define PATH_REPLAN      (1.0f)
#define PATH_ARRIVE      (0.45f)
#define PATH_GOAL_MOVED  (2.0f)
#define PATH_STUCK_TIME  (2.0f)
#define PATH_FLYER_LIFT  (1.0f)

/* the per-manager path budget: samples expanded per second, its cap */
#define PATH_BUDGET_RATE (400000.0f)
#define PATH_BUDGET_MAX  (120000.0f)
#define PATH_BUDGET_KEY  "lf-enemy-ai-path-budget"

/* the gaps unit (G2): a walker this close (flat) to a ladder's end
 * mounts it; it climbs at CLIMB_SPEED and gets off onto the floor
 * nearest the other end within CLIMB_EXIT_RADIUS */
#define LADDER_REACH       (1.0f)
#define CLIMB_SPEED        (1.6f)
#define CLIMB_EXIT_RADIUS  (1.5f)

/* water an aquatic enemy looks for above itself */
#define WATER_PROBE_RISE (60.0f)

/* the player's last stealth check minute (DFU PlayerEntity.TimeOfLastStealthCheck) */
#define STEALTH_MINUTE_KEY "lf-enemy-ai-stealth-minute"

/* DFU SoundClips used here */
#define CLIP_ARROW_SHOOT  (3)
#define CLIP_ARROW_HIT    (4)
#define CLIP_FALL_DAMAGE  (91)
#define CLIP_SWING_HIGH   (106)
#define CLIP_HIT1         (108)
#define CLIP_PARRY1       (428)

/* DFU MobileTypes.Knight_CityWatch and MonsterCareers.Slaughterfish */
#define ID_CITY_WATCH  (146)
#define ID_SLAUGHTERFISH (11)

/* DFU EnemySenses: classic spawn and despawn boxes per spawn distance
 * type, in DF units */
static const gshort spawn_xz[7]       = { 1024, 384, 640, 768, 768, 768, 768 };
static const gshort spawn_y_upper[7]  = { 128, 128, 128, 384, 768, 128, 256 };
static const gshort spawn_y_lower[7]  = { 0, 0, 0, 0, -128, -768, 0 };
static const gshort despawn_xz[7]     = { 1024, 1024, 1024, 1024, 768, 768, 768 };
static const gshort despawn_y[7]      = { 384, 384, 384, 384, 768, 768, 768 };

/* one arrow in flight (DFU DaggerfallMissile with IsArrow) */
typedef struct {
	gfloat position[3];
	gfloat velocity[3];
	gfloat age;
} Arrow;

/* the walk-grid budget shared by the enemies of one manager */
typedef struct {
	LfEnemyAi *leader;      /* weak: the AI whose updates refill it */
	gfloat     tokens;
} PathBudget;

struct _LfEnemyAi {
	GObject          parent_instance;

	LfEnemy         *enemy;         /* weak: the enemy owns the AI */
	LfEntity        *target;        /* weak: DFU senses.Target */
	LfEntity        *secondary;     /* weak: DFU SecondaryTarget */
	LfEnemyAiState   state;

	gboolean         moving;        /* the last update moved the enemy */
	gboolean         rotating;      /* the heading changed at the last classic update */
	gfloat           last_yaw;
	gfloat           classic_timer; /* accumulator of classic updates */
	gboolean         classic_tick;  /* this update is a classic update */
	gdouble          clock;         /* seconds of updates (DFU Time.time) */

	/* --- senses --- */
	guint            spawn_type;
	gboolean         would_be_spawned;
	gboolean         player_in_sight;
	gfloat           target_update_ticks;
	gboolean         in_sight;
	gboolean         in_earshot;
	gboolean         detected;
	gboolean         blocked;       /* the target's illusion hides it (M5) */
	gboolean         has_last_known;
	gfloat           last_known[3];
	gfloat           old_last_known[3];
	gfloat           predicted[3];
	gboolean         has_predicted;
	gfloat           predicted_no_lead[3];
	gboolean         has_predicted_no_lead;
	gfloat           last_position_diff[3];
	gboolean         aware_for_prediction;
	gfloat           predict_timer;
	gboolean         predict_now;
	gint             last_had_los;
	gint             give_up;
	gfloat           distance;      /* to the target, or its last known position */
	gfloat           last_distance;
	gfloat           rate_of_approach;
	LfEntity        *target_last_update; /* weak */
	gboolean         saw_secondary;
	gfloat           secondary_position[3];
	gboolean         barked;
	gboolean         encountered_player;
	guint32          stealth_minute;
	gboolean         stealth_checked;
	gfloat           player_last[3];
	gboolean         has_player_last;
	gfloat           player_speed;
	guint64          door;          /* DFU LastKnownDoor, NONE */
	gfloat           door_distance;

	/* --- motor --- */
	gfloat           velocity_y;
	gboolean         grounded;
	gboolean         falls;
	gboolean         flyer_falls;
	gfloat           last_grounded_y;
	gboolean         has_grounded_y;
	gfloat           knockback_speed;
	gfloat           knockback_direction[3];
	gboolean         bashing;
	gfloat           change_state_timer;
	gfloat           move_in_timer;
	gboolean         move_in_for_attack;
	gfloat           retreat_multiplier;
	gboolean         pursuing;
	gboolean         retreating;
	gboolean         backing_up;
	gboolean         pause_pursuit;
	gfloat           strafe_timer;
	gboolean         do_strafe;
	gboolean         strafe_left;
	gfloat           strafe_angle;  /* radians around the destination */
	gfloat           destination[3];
	gboolean         has_destination;
	gint             search_mult;
	gfloat           avoid_timer;   /* DFU avoidObstaclesTimer */
	gfloat           detour_destination[3];
	gboolean         checking_clockwise;
	gfloat           clockwise_timer;
	gboolean         did_clockwise_check;
	gdouble          last_stuck;
	gboolean         obstacle;      /* last ObstacleCheck */
	gboolean         upward_slope;
	gboolean         found_door;
	gboolean         fall_detected;
	gfloat           water_level;
	gboolean         water_probed;

	/* --- walk-grid path --- */
	GArray          *path;          /* gfloat triples */
	guint            path_index;
	gfloat           path_goal[3];
	gfloat           replan_timer;
	gfloat           path_progress_timer;
	gfloat           path_best;
	guint            paths_found;
	gboolean         following_path;

	/* --- the gaps unit (G2): a ladder climbed (ai.climb-ladders) --- */
	gboolean         climbing;
	gfloat           climb_points[9];   /* up to three kinematic legs */
	guint            climb_n;
	guint            climb_i;
	guint            climbs;            /* ladders climbed (tests) */

	/* --- attack --- */
	gfloat           melee_timer;
	gulong           attack_handler;
	LfEntityManager *manager;       /* weak, during an update (hit frame handler) */
	GArray          *arrows;        /* Arrow */

	/* --- sounds --- */
	gfloat           attract_wait;
	gfloat           attract_counter;
	gint             voice_race;    /* DFU RaceForSounds, 1 .. 5 */

	/* --- M12 (U12.2): tactics, telegraphs, poise, prop cover --- */
	LfEnemyTactics   tactics;
	LfTacticsOrder   order;
	gboolean         tactic_stalled;  /* the last straight tactic walk made no headway */
	gboolean         opt_tactics;    /* ai.tactics, read each update */
	gboolean         opt_telegraphs; /* combat.telegraphs */
	gboolean         opt_poise;      /* combat.poise */
	gboolean         opt_wear;       /* combat.wear (G9) */
	gboolean         opt_enemy_techniques; /* combat.enemy-techniques (G9) */
	LfWeaponTechnique technique;    /* the wound-up blow's technique (G9) */
	gboolean         opt_prop_cover; /* ai.prop-cover */
	gfloat           windup;         /* seconds left of a telegraphed wind-up */
	gfloat           windup_length;
	guint            windup_variant;
	gboolean         struck_pending; /* a melee blow started (for the tactics) */
	gboolean         shot_pending;   /* a shot or a ranged spell went out */
	gboolean         staggered;      /* the last update found the enemy staggered */

	/* --- budget --- */
	gboolean         dormant;
	gfloat           dormant_delta;
	gboolean         initialised;
	gboolean         senses_started;

	/* --- M17 (U17.2): driven by a bot brain --- */
	gboolean         commanded;
	gboolean         has_command_point;
	gfloat           command_point[3];
	gfloat           command_tolerance;
	gboolean         command_run;
	gfloat           aim_error;     /* degrees; widens commanded blows and arrows */
};

G_DEFINE_FINAL_TYPE(LfEnemyAi, lf_enemy_ai, G_TYPE_OBJECT)

enum {
	SIGNAL_STATE_CHANGED,
	SIGNAL_ATTACKED,
	SIGNAL_SOUND,
	SIGNAL_PACIFIED,
	SIGNAL_DOOR_OPENED,
	SIGNAL_TELEGRAPH,
	SIGNAL_TECHNIQUE,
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
	g_clear_weak_pointer(&self->secondary);
	g_clear_weak_pointer(&self->target_last_update);
	g_clear_weak_pointer(&self->manager);
	G_OBJECT_CLASS(lf_enemy_ai_parent_class)->dispose(object);
}

static void
lf_enemy_ai_finalize(GObject *object)
{
	LfEnemyAi *self;

	self = LF_ENEMY_AI(object);
	g_array_unref(self->path);
	g_array_unref(self->arrows);
	G_OBJECT_CLASS(lf_enemy_ai_parent_class)->finalize(object);
}

static void
lf_enemy_ai_class_init(LfEnemyAiClass *klass)
{
	G_OBJECT_CLASS(klass)->dispose = lf_enemy_ai_dispose;
	G_OBJECT_CLASS(klass)->finalize = lf_enemy_ai_finalize;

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

	/**
	 * LfEnemyAi::sound:
	 * @ai: the AI
	 * @kind: "bark", "move", "attack", "hit", "parry", "miss", "voice",
	 *   "arrow-shoot", "arrow-hit" or "fall-damage"
	 * @clip: the DAGGER.SND clip
	 * @volume: 0 .. 1
	 */
	signals[SIGNAL_SOUND] = g_signal_new("sound", G_TYPE_FROM_CLASS(klass),
		G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 3,
		G_TYPE_STRING, G_TYPE_INT, G_TYPE_FLOAT);

	/**
	 * LfEnemyAi::pacified:
	 * @ai: the AI
	 * @skill: the #LfSkill (language) that calmed the enemy
	 */
	signals[SIGNAL_PACIFIED] = g_signal_new("pacified", G_TYPE_FROM_CLASS(klass),
		G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 1, G_TYPE_INT);

	/**
	 * LfEnemyAi::door-opened:
	 * @ai: the AI
	 * @load_id: the load id of the door it opened
	 */
	signals[SIGNAL_DOOR_OPENED] = g_signal_new("door-opened", G_TYPE_FROM_CLASS(klass),
		G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 1, G_TYPE_UINT64);

	/**
	 * LfEnemyAi::telegraph:
	 * @ai: the AI
	 * @seconds: how long the wind-up lasts before the blow is swung
	 *
	 * M12 (`combat.telegraphs`): a melee blow is being wound up.
	 */
	signals[SIGNAL_TELEGRAPH] = g_signal_new("telegraph", G_TYPE_FROM_CLASS(klass),
		G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 1, G_TYPE_FLOAT);

	/**
	 * LfEnemyAi::technique:
	 * @ai: the AI
	 * @technique: the #LfWeaponTechnique the landed blow carried
	 *
	 * G9 (`combat.enemy-techniques`): a wound-up blow struck with a
	 * technique of the foe's weapon.
	 */
	signals[SIGNAL_TECHNIQUE] = g_signal_new("technique", G_TYPE_FROM_CLASS(klass),
		G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 1, G_TYPE_INT);
}

static void
lf_enemy_ai_init(LfEnemyAi *self)
{
	self->state = LF_ENEMY_AI_STATE_IDLE;
	self->move_in_for_attack = TRUE;
	self->retreat_multiplier = 2.25f;
	self->grounded = TRUE;
	self->door = LF_SCENE_OBJECT_LOAD_ID_NONE;
	self->water_level = LF_ENEMY_AI_NO_WATER;
	/* the first classic update looks for targets at once */
	self->target_update_ticks = TARGET_UPDATE_TICKS + 1.0f;
	self->path = g_array_new(FALSE, FALSE, sizeof(gfloat));
	self->arrows = g_array_new(FALSE, FALSE, sizeof(Arrow));
	lf_enemy_tactics_reset(&self->tactics);
	self->order.tactic = LF_ENEMY_TACTIC_NONE;
	self->order.may_strike = TRUE;
	self->order.may_shoot = TRUE;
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

/* an entity's eye: DFU uses the controller centre plus a third of the height */
static void
entity_eye(
	LfEntity *entity,
	gfloat   *out
){
	lf_entity_get_position(entity, out);
	out[1] += entity_height(entity) * (0.5f + 1.0f / 3.0f);
}

/* the controller centre DFU measures from (feet plus half the height) */
static void
entity_centre(
	LfEntity *entity,
	gfloat   *out
){
	lf_entity_get_position(entity, out);
	out[1] += entity_height(entity) * 0.5f;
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

/*
 * config_bool_default:
 * Options the enemy AI lane asked for (docs/design/lane-requests/
 * enemy-ai.org) are read only once the configuration has them; until
 * then their default applies.
 */
static gboolean
config_bool_default(
	LfEntityManager *manager,
	const gchar     *name,
	gboolean         fallback
){
	LfConfig *config;

	config = lf_entity_manager_get_config(manager);
	if (config == NULL || g_object_class_find_property(G_OBJECT_GET_CLASS(config), name) == NULL)
		return fallback;
	return config_bool(manager, name);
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

static gboolean
swims(LfEnemyAi *self)
{
	return lf_enemy_get_definition(self->enemy)->behaviour == LF_MOBILE_BEHAVIOUR_AQUATIC;
}

static gboolean
has_flag(
	LfEntity            *entity,
	LfEntityEffectFlags  flag
){
	LfEffectManager *effects;

	effects = lf_entity_get_effects(entity);
	return effects != NULL && lf_effect_manager_has_flag(effects, flag);
}

static gboolean
levitating(LfEnemyAi *self)
{
	return has_flag(LF_ENTITY(self->enemy), LF_ENTITY_EFFECT_FLAGS_LEVITATING);
}

/* DFU flies: flyers and spectral enemies */
static gboolean
flies(LfEnemyAi *self)
{
	return can_fly(lf_enemy_get_definition(self->enemy));
}

static LfSession *
get_session(LfEnemyAi *self)
{
	LfEffectManager *effects;

	effects = lf_entity_get_effects(LF_ENTITY(self->enemy));
	return effects != NULL ? lf_effect_manager_get_session(effects) : NULL;
}

/* the action system doors go through: the session's, else the manager's */
static LfActionSystem *
get_actions(
	LfEnemyAi       *self,
	LfEntityManager *manager
){
	LfSession *session;
	gpointer data;

	session = get_session(self);
	if (session != NULL && lf_session_get_action_system(session) != NULL)
		return lf_session_get_action_system(session);
	if (manager == NULL)
		return NULL;
	data = g_object_get_data(G_OBJECT(manager), LF_ENEMY_AI_ACTIONS_KEY);
	return data != NULL && LF_IS_ACTION_SYSTEM(data) ? LF_ACTION_SYSTEM(data) : NULL;
}

/* the action door behind a load id, NULL for anything else */
static LfSceneObject *
find_door(
	LfEnemyAi       *self,
	LfEntityManager *manager,
	guint64          load_id
){
	LfActionSystem *actions;
	LfSceneObject *object;

	if (load_id == LF_SCENE_OBJECT_LOAD_ID_NONE)
		return NULL;
	actions = get_actions(self, manager);
	if (actions == NULL)
		return NULL;
	object = lf_action_system_find_object(actions, load_id);
	if (object == NULL || lf_scene_object_get_door(object) == NULL)
		return NULL;
	return object;
}

/* DFU DaggerfallEntity.IsClassEnemyId without the city watch: whose
 * attract and attack sounds EnemySounds mutes */
static gboolean
mute_human_sounds(LfEnemyAi *self)
{
	gint id;

	id = lf_enemy_get_mobile_id(self->enemy);
	return lf_mobile_enemy_id_is_class(id) && id != ID_CITY_WATCH;
}

/* a new event of @point about @self's enemy (load-id as a string,
 * mobile-id), or NULL when nobody listens */
static LfHookEvent *
enemy_event(
	LfEnemyAi       *self,
	LfEntityManager *manager,
	LfHookPoint      point
){
	LfHookBus *hooks;
	LfHookEvent *event;
	g_autofree gchar *load_id = NULL;

	hooks = manager != NULL ? lf_entity_manager_get_hooks(manager) : NULL;
	if (hooks == NULL || lf_hook_bus_get_handler_count(hooks, point) == 0)
		return NULL;
	event = lf_hook_event_new(point);
	load_id = g_strdup_printf("%" G_GUINT64_FORMAT, lf_entity_get_load_id(LF_ENTITY(self->enemy)));
	lf_hook_event_set_string(event, "load-id", load_id);
	lf_hook_event_set_int(event, "mobile-id", lf_enemy_get_mobile_id(self->enemy));
	return event;
}

/*
 * emit_sound:
 * Every enemy sound goes out here: the enemy-sound hook (M7 contract;
 * a consuming handler mutes or replaces the sound), #LfEnemyAi::sound
 * for listeners, then the session's positional sound at @volume, or
 * LfEntityManager::sound without a session (volume 1).
 */
static void
emit_sound(
	LfEnemyAi       *self,
	LfEntityManager *manager,
	const gchar     *kind,
	gint             clip,
	const gfloat    *position,
	gfloat           volume
){
	LfSession *session;
	gfloat where[3];

	if (clip < 0)
		return;
	if (position == NULL) {
		lf_entity_get_position(LF_ENTITY(self->enemy), where);
		position = where;
	}
	{
		g_autoptr(LfHookEvent) event = NULL;

		event = enemy_event(self, manager, LF_HOOK_ENEMY_SOUND);
		if (event != NULL) {
			lf_hook_event_set_int(event, "clip", clip);
			lf_hook_event_set_string(event, "kind", kind);
			lf_hook_event_set_double(event, "volume", (gdouble)volume);
			lf_hook_event_set_double(event, "x", (gdouble)position[0]);
			lf_hook_event_set_double(event, "y", (gdouble)position[1]);
			lf_hook_event_set_double(event, "z", (gdouble)position[2]);
			if (lf_hook_bus_emit(lf_entity_manager_get_hooks(manager), event))
				return;
		}
	}
	g_signal_emit(self, signals[SIGNAL_SOUND], 0, kind, clip, volume);
	session = get_session(self);
	if (session != NULL && volume < 1.0f)
		lf_session_play_sound(session, clip, position, volume);
	else if (manager != NULL)
		lf_entity_manager_emit_sound_private(manager, clip, position);
}

/* the arrow shooter's or attacker's weapon for the attack formulas */
static LfItem *
right_hand(LfEntity *entity)
{
	LfEquipTable *equipment;

	equipment = lf_entity_get_equipment(entity);
	return equipment != NULL ? lf_equip_table_get_item(equipment, LF_EQUIP_SLOT_RIGHT_HAND) : NULL;
}

static void
normalise(gfloat *v)
{
	gfloat length;

	length = sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
	if (length < 1e-6f)
		return;
	v[0] /= length;
	v[1] /= length;
	v[2] /= length;
}

/* engine Y of the world's water, or none: a water triangle straight above */
static gfloat
probe_water(
	LfEntityManager *manager,
	const gfloat    *position
){
	LfCollisionWorld *collision;
	gfloat surface;

	/* water triangles are water rectangles of the collision world, not
	 * ray targets (movement lane): the surface over the position, if it
	 * is not too far above */
	collision = lf_entity_manager_get_collision_world(manager);
	if (collision == NULL || !lf_collision_world_get_water_surface(collision, position, &surface) ||
	    surface < position[1] || surface - position[1] > WATER_PROBE_RISE)
		return LF_ENEMY_AI_NO_WATER;
	return surface;
}

/* whether the player stands in a dungeon or building (DFU IsPlayerInside);
 * without a world (tests, tools) the AI assumes inside */
static gboolean
player_inside(LfEntityManager *manager)
{
	LfWorld *world;
	LfSpace space;

	world = lf_entity_manager_get_world(manager);
	if (world == NULL)
		return TRUE;
	space = lf_world_get_space(world);
	return space == LF_SPACE_DUNGEON || space == LF_SPACE_INTERIOR;
}

/* ------------------------------------------------------------------ */
/* Senses                                                               */

/*
 * lf_enemy_ai_can_see:
 * DFU CanSeeTarget: within sight range, inside the field of view and
 * nothing of the world between the two eyes.  A door met by the ray is
 * remembered as the last known door.  Without a collision world only
 * range and field of view count.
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
	if (!lf_collision_world_raycast(collision, eye, direction, distance, &hit))
		/* M12 (ai.prop-cover): a large prop between the eyes hides */
		return !lf_prop_cover_blocks(lf_entity_manager_get_config(manager), collision, eye, direction,
		                             distance, NULL);
	/* the door between them is the one to open (DFU actionDoor) */
	if (hit.object_load_id != LF_SCENE_OBJECT_LOAD_ID_NONE &&
	    find_door(self, manager, hit.object_load_id) != NULL) {
		self->door = hit.object_load_id;
		self->door_distance = hit.distance;
	}
	return FALSE;
}

/*
 * can_hear:
 * DFU CanHearTarget: within hearing range and no static geometry (doors
 * and other objects do not block) on the ray between the centres.
 */
static gboolean
can_hear(
	LfEnemyAi       *self,
	LfEntityManager *manager,
	LfEntity        *other
){
	LfCollisionWorld *collision;
	gfloat feet[3];
	gfloat other_feet[3];
	gfloat origin[3];
	gfloat direction[3];
	gfloat distance;
	guint i;

	lf_entity_get_position(LF_ENTITY(self->enemy), feet);
	lf_entity_get_position(other, other_feet);
	distance = lf_entity_distance(feet, other_feet);
	if (distance >= LF_ENEMY_AI_HEARING_RANGE +
	                (gfloat)lf_enemy_get_definition(self->enemy)->hearing_modifier)
		return FALSE;
	collision = lf_entity_manager_get_collision_world(manager);
	if (collision == NULL || distance < 1e-4f)
		return TRUE;
	entity_centre(LF_ENTITY(self->enemy), origin);
	entity_centre(other, other_feet);
	direction[0] = other_feet[0] - origin[0];
	direction[1] = other_feet[1] - origin[1];
	direction[2] = other_feet[2] - origin[2];
	distance = sqrtf(direction[0] * direction[0] + direction[1] * direction[1] +
	                 direction[2] * direction[2]);
	if (distance < 1e-4f)
		return TRUE;
	direction[0] /= distance;
	direction[1] /= distance;
	direction[2] /= distance;
	/* objects do not block: look past them for static geometry */
	for (i = 0; i < 4; i++) {
		LfCollisionHit hit;

		if (!lf_collision_world_raycast(collision, origin, direction, distance, &hit))
			return TRUE;
		if (hit.object_load_id == LF_SCENE_OBJECT_LOAD_ID_NONE)
			return FALSE;
		origin[0] += direction[0] * (hit.distance + 0.01f);
		origin[1] += direction[1] * (hit.distance + 0.01f);
		origin[2] += direction[2] * (hit.distance + 0.01f);
		distance -= hit.distance + 0.01f;
		if (distance <= 0.0f)
			return TRUE;
	}
	return TRUE;
}

/*
 * may_target:
 * DFU GetTargets' rules: never the player while not hostile or a player
 * ally; a non-hostile enemy never attacks player allies; allies only
 * attack hostile enemies; with infighting enemies of other teams,
 * without it no enemy unless allied with the player; a town watch
 * defender and a hostile monster always (U12.4).  Dead entities,
 * NPCs and other non-enemies never.
 */
static gboolean
may_target(
	LfEnemyAi *self,
	LfEntity  *other,
	gboolean   infighting
){
	LfEntity *me;
	LfMobileTeam team;

	me = LF_ENTITY(self->enemy);
	if (other == me || lf_entity_is_dead(other))
		return FALSE;
	team = lf_entity_get_team(me);
	if (LF_IS_PLAYER(other))
		return lf_enemy_is_hostile(self->enemy) && team != LF_MOBILE_TEAM_PLAYER_ALLY;
	if (!LF_IS_ENEMY(other))
		return FALSE;
	/* the town watch (U12.4): defenders and the monsters they fight */
	if (lf_enemy_is_defender(self->enemy) || lf_enemy_is_defender(LF_ENEMY(other)))
		return lf_enemy_is_watch_foe(self->enemy, LF_ENEMY(other));
	if (!lf_enemy_is_hostile(self->enemy) && lf_entity_get_team(other) == LF_MOBILE_TEAM_PLAYER_ALLY)
		return FALSE;
	if (team == LF_MOBILE_TEAM_PLAYER_ALLY)
		return lf_enemy_is_hostile(LF_ENEMY(other));
	/* a hostile enemy may always take on the player's allies (M17: the
	 * rule the comment above always stated; without it bot companions
	 * and charmed foes were never fought back without infighting) */
	if (lf_entity_get_team(other) == LF_MOBILE_TEAM_PLAYER_ALLY)
		return TRUE;
	return infighting && lf_entity_get_team(other) != team;
}

/* one GetTargets candidate before its sight ray */
typedef struct {
	LfEntity *entity;
	gfloat    base;       /* +5 for an enemy without a target */
	gfloat    near;       /* 30 - distance, at least 0 */
	gboolean  need_sight; /* an enemy that would not be spawned counts only seen */
	guint     index;      /* DFU's candidate order (ties keep the first) */
} TargetCandidate;

/* best possible priority first, then DFU's order */
static gint
compare_candidates(
	gconstpointer a,
	gconstpointer b
){
	const TargetCandidate *x;
	const TargetCandidate *y;
	gfloat ux;
	gfloat uy;

	x = (const TargetCandidate *)a;
	y = (const TargetCandidate *)b;
	ux = x->base + 10.0f + x->near;
	uy = y->base + 10.0f + y->near;
	if (ux != uy)
		return ux > uy ? -1 : 1;
	return x->index < y->index ? -1 : (x->index > y->index ? 1 : 0);
}

/* (priority, order) beats (best, best_index) */
static gboolean
beats(
	gfloat priority,
	guint  index,
	gfloat best,
	guint  best_index
){
	return priority > best || (priority == best && index < best_index);
}

/*
 * get_targets:
 * DFU GetTargets: every candidate (the active space's enemies, then the
 * player) by priority: +5 for an enemy without a target of its own, +10
 * when seen, plus 30 - distance.  An enemy that would not be spawned in
 * classic counts only when seen.  The best becomes the target (none
 * when there are no candidates), the second best the secondary target
 * with enhanced combat AI.
 *
 * Cheaper than DFU's loop with the same result (M7 contract, perf lane
 * request 4): the cheap rules (may_target(), the distance part) go
 * first for every candidate, then sight rays are cast best possible
 * priority first and stop once no remaining candidate can beat the
 * places still open (the best, or the second with enhanced combat AI).
 * Ties keep DFU's candidate order.
 */
static void
get_targets(
	LfEnemyAi       *self,
	LfEntityManager *manager,
	gboolean         enhanced
){
	g_autoptr(GArray) candidates = NULL;
	LfEntity *best;
	LfEntity *second;
	LfPlayer *player;
	gfloat best_priority;
	gfloat second_priority;
	guint best_index;
	guint second_index;
	gboolean saw_best;
	gboolean saw_second;
	gfloat feet[3];
	gboolean infighting;
	guint count;
	guint i;

	infighting = config_bool(manager, "enhancements-enemy-infighting");
	lf_entity_get_position(LF_ENTITY(self->enemy), feet);
	best = NULL;
	second = NULL;
	best_priority = -1.0f;
	second_priority = -1.0f;
	best_index = G_MAXUINT;
	second_index = G_MAXUINT;
	saw_best = FALSE;
	saw_second = FALSE;

	/* --- 1. the cheap rules for every candidate --- */
	candidates = g_array_new(FALSE, FALSE, sizeof(TargetCandidate));
	player = lf_entity_manager_get_player(manager);
	count = lf_entity_manager_get_count(manager);
	for (i = 0; i <= count; i++) {
		TargetCandidate c;
		gfloat other[3];

		c.entity = i < count ? lf_entity_manager_get_entity(manager, i) :
		           (player != NULL ? LF_ENTITY(player) : NULL);
		if (c.entity == NULL || !may_target(self, c.entity, infighting))
			continue;
		c.base = 0.0f;
		c.need_sight = FALSE;
		if (LF_IS_ENEMY(c.entity)) {
			LfEnemyAi *other_ai;

			other_ai = lf_enemy_get_ai(LF_ENEMY(c.entity));
			if (other_ai != NULL && !other_ai->would_be_spawned)
				c.need_sight = TRUE;
			if (other_ai != NULL && other_ai->target == NULL)
				c.base = 5.0f;
		}
		lf_entity_get_position(c.entity, other);
		c.near = MAX(30.0f - lf_entity_distance(feet, other), 0.0f);
		c.index = i;
		g_array_append_val(candidates, c);
	}
	g_array_sort(candidates, compare_candidates);

	/* --- 2. sight rays, best possible first --- */
	for (i = 0; i < candidates->len; i++) {
		TargetCandidate *c;
		gfloat priority;
		gboolean see;

		c = &g_array_index(candidates, TargetCandidate, i);
		/* nobody left can take an open place */
		if (!beats(c->base + 10.0f + c->near, c->index,
		           enhanced ? second_priority : best_priority,
		           enhanced ? second_index : best_index))
			break;
		see = lf_enemy_ai_can_see(self, manager, c->entity);
		if (c->need_sight && !see)
			continue;
		priority = c->base + (see ? 10.0f : 0.0f) + c->near;
		if (beats(priority, c->index, best_priority, best_index)) {
			second_priority = best_priority;
			second_index = best_index;
			second = best;
			saw_second = saw_best;
			best_priority = priority;
			best_index = c->index;
			best = c->entity;
			saw_best = see;
		} else if (beats(priority, c->index, second_priority, second_index)) {
			second_priority = priority;
			second_index = c->index;
			second = c->entity;
			saw_second = see;
		}
	}

	if (best != self->target) {
		g_set_weak_pointer(&self->target, best);
		self->has_last_known = FALSE;
		self->has_predicted = FALSE;
		self->detected = FALSE;
	}
	self->in_sight = saw_best;
	if (enhanced && second != NULL) {
		g_set_weak_pointer(&self->secondary, second);
		self->saw_secondary = saw_second;
		if (saw_second)
			lf_entity_get_position(second, self->secondary_position);
	}
}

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

	if (self->target == NULL)
		return FALSE;
	/* M21 (U21.6): a ghost is not seen, heard or followed, whatever sees through */
	if (lf_spirit_entity_is_ghost(self->target))
		return TRUE;
	if (lf_enemy_get_definition(self->enemy)->sees_through_invisibility)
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

/*
 * update_would_be_spawned:
 * DFU WouldBeSpawnedInClassic at classic rate: within 1094 DF units of
 * the player, outside always within 4096 units, inside within the
 * spawn box of the enemy's spawn distance type (the larger despawn box
 * once it was in).
 */
static void
update_would_be_spawned(
	LfEnemyAi       *self,
	LfEntityManager *manager
){
	LfPlayer *player;
	gfloat feet[3];
	gfloat player_feet[3];
	gfloat upper_xz;
	gfloat upper_y;
	gfloat lower_y;
	gfloat y_diff;
	gboolean inside;
	guint index;

	player = lf_entity_manager_get_player(manager);
	if (player == NULL) {
		self->would_be_spawned = FALSE;
		return;
	}
	lf_entity_get_position(LF_ENTITY(self->enemy), feet);
	lf_entity_get_position(LF_ENTITY(player), player_feet);
	if (lf_entity_distance(feet, player_feet) >= 1094.0f * GLOBAL_SCALE) {
		self->would_be_spawned = FALSE;
		return;
	}
	inside = player_inside(manager);
	index = MIN(self->spawn_type, 6u);
	upper_y = 0.0f;
	lower_y = 0.0f;
	if (!inside) {
		upper_xz = 4096.0f * GLOBAL_SCALE;
	} else if (!self->would_be_spawned) {
		upper_xz = (gfloat)spawn_xz[index] * GLOBAL_SCALE;
		upper_y = (gfloat)spawn_y_upper[index] * GLOBAL_SCALE;
		lower_y = (gfloat)spawn_y_lower[index] * GLOBAL_SCALE;
	} else {
		upper_xz = (gfloat)despawn_xz[index] * GLOBAL_SCALE;
		upper_y = (gfloat)despawn_y[index] * GLOBAL_SCALE;
	}
	y_diff = feet[1] - player_feet[1];
	self->would_be_spawned = lf_entity_distance_xz(feet, player_feet) <= upper_xz;
	if (inside) {
		if (lower_y == 0.0f) {
			if (fabsf(y_diff) > upper_y)
				self->would_be_spawned = FALSE;
		} else if (y_diff < lower_y || y_diff > upper_y) {
			self->would_be_spawned = FALSE;
		}
	}
}

/* the current classic game minute: the world's clock, else the AI's own
 * at the classic time scale of 12 */
static guint32
game_minute(
	LfEnemyAi       *self,
	LfEntityManager *manager
){
	LfWorld *world;

	world = lf_entity_manager_get_world(manager);
	if (world != NULL && lf_world_get_clock(world) != NULL)
		return lf_world_time_to_classic(lf_world_get_clock(world));
	return (guint32)(self->clock * 12.0 / 60.0);
}

/* tracks the player's speed between updates (DFU PlayerMotor's speed) */
static void
track_player(
	LfEnemyAi       *self,
	LfEntityManager *manager,
	gfloat           delta
){
	LfPlayer *player;
	gfloat feet[3];

	player = lf_entity_manager_get_player(manager);
	if (player == NULL)
		return;
	lf_entity_get_position(LF_ENTITY(player), feet);
	if (self->has_player_last && delta > 0.0f)
		self->player_speed = lf_entity_distance_xz(feet, self->player_last) / delta;
	memcpy(self->player_last, feet, sizeof(feet));
	self->has_player_last = TRUE;
}

/*
 * stealth_check:
 * DFU EnemySenses.StealthCheck: only while the enemy would be spawned
 * in classic and the target is within 1024 DF units, once per game
 * minute.  A player moving at less than half speed is only checked on
 * even minutes; one moving faster is always found once met.  The
 * player tallies Stealth once per minute.  Detected unless the roll
 * beats 2 * (distance in DF units * Stealth >> 10).
 */
static gboolean
stealth_check(
	LfEnemyAi       *self,
	LfEntityManager *manager
){
	guint32 minute;
	gint stealth;
	gint chance;

	if (!self->would_be_spawned || self->distance > 1024.0f * GLOBAL_SCALE || self->target == NULL)
		return FALSE;
	minute = game_minute(self, manager);
	if (self->stealth_checked && minute == self->stealth_minute)
		return self->detected;

	if (LF_IS_PLAYER(self->target)) {
		LfPlayer *player;
		gfloat walk;

		player = LF_PLAYER(self->target);
		walk = ((gfloat)lf_entity_get_attribute(self->target, LF_ATTRIBUTE_SPEED) + WALK_BASE) /
		       (SPEED_RATIO * 10.0f);
		if (self->player_speed <= walk * 0.5f) {
			if ((minute & 1u) == 1u)
				return self->detected;
		} else if (self->encountered_player) {
			return TRUE;
		}
		if (GPOINTER_TO_UINT(g_object_get_data(G_OBJECT(player), STEALTH_MINUTE_KEY)) != minute) {
			lf_player_tally_skill(player, LF_SKILL_STEALTH, 1);
			g_object_set_data(G_OBJECT(player), STEALTH_MINUTE_KEY, GUINT_TO_POINTER(minute));
		}
	}
	self->stealth_minute = minute;
	self->stealth_checked = TRUE;
	stealth = lf_entity_get_skill(self->target, LF_SKILL_STEALTH);
	/* no session on the entity, or the option off: the classic expression */
	chance = lf_thief_gear_stealth_chance(self->target,
	                                      (gint)(self->distance / GLOBAL_SCALE), stealth);
	return lf_random_range(lf_entity_manager_get_random(manager), 1, 101) > chance;
}

/*
 * predict_next:
 * DFU PredictNextTargetPos: where to aim to meet the target moving at
 * its last observed velocity with a body or missile of @speed; the
 * assumed current position is the last known one unless the target is
 * out of sight and the remembered lead is clear.  A prediction behind a
 * wall falls back to the assumed position.
 */
static void
predict_next(
	LfEnemyAi       *self,
	LfEntityManager *manager,
	gfloat           speed,
	gfloat          *out
){
	LfCollisionWorld *collision;
	gfloat assumed[3];
	gfloat feet[3];
	gfloat d[3];
	gfloat v[3];
	gfloat a;
	gfloat b;
	gfloat c;
	gfloat t;
	gfloat divisor;
	guint i;

	collision = lf_entity_manager_get_collision_world(manager);
	lf_entity_get_position(LF_ENTITY(self->enemy), feet);
	if (!self->has_predicted_no_lead) {
		memcpy(self->predicted_no_lead, self->last_known, sizeof(gfloat) * 3);
		self->has_predicted_no_lead = TRUE;
	}
	memcpy(assumed, self->last_known, sizeof(assumed));
	if (!self->in_sight && !self->in_earshot && collision != NULL) {
		LfCollisionHit hit;
		gfloat direction[3];
		gfloat range;

		range = LF_ENEMY_AI_SIGHT_RANGE + (gfloat)lf_enemy_get_definition(self->enemy)->sight_modifier;
		for (i = 0; i < 3; i++)
			direction[i] = self->predicted_no_lead[i] - feet[i];
		normalise(direction);
		if (lf_entity_distance(self->predicted, feet) <= range &&
		    lf_collision_world_raycast(collision, feet, direction, range, &hit))
			memcpy(assumed, self->predicted_no_lead, sizeof(assumed));
	}

	divisor = PREDICTION_INTERVAL;
	if (self->predict_timer != 0.0f) {
		divisor = self->predict_timer;
		for (i = 0; i < 3; i++)
			self->last_position_diff[i] = self->last_known[i] - self->old_last_known[i];
	}
	for (i = 0; i < 3; i++) {
		d[i] = assumed[i] - feet[i];
		v[i] = self->last_position_diff[i] / divisor;
	}
	a = v[0] * v[0] + v[1] * v[1] + v[2] * v[2] - speed * speed;
	b = 2.0f * (d[0] * v[0] + d[1] * v[1] + d[2] * v[2]);
	c = d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
	t = -1.0f;
	if (fabsf(a) >= 1e-5f) {
		gfloat disc;

		disc = b * b - 4.0f * a * c;
		if (disc >= 0.0f) {
			gfloat root;

			root = sqrtf(disc) * (a < 0.0f ? -1.0f : 1.0f);
			t = (-b - root) / (2.0f * a);
			if (t < 0.0f)
				t = (-b + root) / (2.0f * a);
		}
	} else if (fabsf(b) >= 1e-5f) {
		t = -c / b;
	}

	memcpy(out, assumed, sizeof(gfloat) * 3);
	if (t >= 0.0f) {
		for (i = 0; i < 3; i++)
			out[i] = assumed[i] + v[i] * t;
		if (collision != NULL) {
			LfCollisionHit hit;
			gfloat direction[3];
			gfloat length;

			for (i = 0; i < 3; i++)
				direction[i] = out[i] - assumed[i];
			length = sqrtf(direction[0] * direction[0] + direction[1] * direction[1] +
			               direction[2] * direction[2]);
			if (length > 1e-4f) {
				normalise(direction);
				if (lf_collision_world_raycast(collision, assumed, direction, length, &hit))
					memcpy(out, assumed, sizeof(gfloat) * 3);
			}
		}
	}
	for (i = 0; i < 3; i++)
		self->predicted_no_lead[i] = assumed[i] + self->last_position_diff[i];
}

/*
 * lf_enemy_ai_get_language_skill:
 * DFU FormulaHelper.GetEnemyEntityLanguageSkill (the BCHG variant:
 * thieves' classes Streetwise, other humanoids Etiquette).
 */
LfSkill
lf_enemy_ai_get_language_skill(gint mobile_id)
{
	if (lf_mobile_enemy_id_is_class(mobile_id)) {
		switch (mobile_id - LF_MOBILE_ENEMY_FIRST_CLASS_ID) {
		case 5:    /* Nightblade */
		case 7:    /* Burglar */
		case 8:    /* Rogue */
		case 9:    /* Acrobat */
		case 10:   /* Thief */
		case 11:   /* Assassin */
			return LF_SKILL_STREETWISE;
		default:
			return LF_SKILL_ETIQUETTE;
		}
	}
	switch (mobile_id) {
	case 7: case 12: case 21: case 24:          /* orcs */
		return LF_SKILL_ORCISH;
	case 13:                                    /* harpy */
		return LF_SKILL_HARPY;
	case 16: case 22:                           /* giant, gargoyle */
		return LF_SKILL_GIANTISH;
	case 34: case 40:                           /* dragonlings */
		return LF_SKILL_DRAGONISH;
	case 10: case 42:                           /* nymph, lamia */
		return LF_SKILL_NYMPH;
	case 25: case 26: case 27: case 29: case 31: /* daedra */
		return LF_SKILL_DAEDRIC;
	case 2:                                     /* spriggan */
		return LF_SKILL_SPRIGGAN;
	case 8:                                     /* centaur */
		return LF_SKILL_CENTAURIAN;
	case 1: case 41:                            /* imp, dreugh */
		return LF_SKILL_IMPISH;
	case 28: case 30: case 32: case 33:         /* vampires, liches */
		return LF_SKILL_ETIQUETTE;
	default:
		return LF_SKILL_NONE;
	}
}

/* a pack's own language first, then the classic rule of the id */
LfSkill
lf_enemy_ai_get_definition_language(const LfMobileEnemy *definition)
{
	if (definition == NULL)
		return LF_SKILL_NONE;
	if (definition->has_language)
		return (LfSkill)definition->language;
	return lf_enemy_ai_get_language_skill(definition->id);
}

/*
 * try_pacify:
 * DFU EnemySenses on the first detection of the player and
 * FormulaHelper.CalculateEnemyPacification: the enemy's language (none
 * for most monsters) against Random.Range(0, 200).  Success makes the
 * enemy non-hostile and tallies the skill 3 times (BCHG); failure
 * tallies it once except for Etiquette and Streetwise.  The Comprehend
 * Languages bonus is not ported (that effect is not registered).
 */
static void
try_pacify(
	LfEnemyAi       *self,
	LfEntityManager *manager
){
	LfPlayer *player;
	LfEntity *entity;
	LfSkill skill;
	gint chance;

	entity = LF_ENTITY(self->enemy);
	if (lf_entity_get_kind(entity) != LF_ENTITY_KIND_MONSTER &&
	    lf_entity_get_kind(entity) != LF_ENTITY_KIND_CLASS)
		return;
	skill = lf_enemy_get_definition(self->enemy) != NULL
	        ? lf_enemy_ai_get_definition_language(lf_enemy_get_definition(self->enemy))
	        : lf_enemy_ai_get_language_skill(lf_enemy_get_mobile_id(self->enemy));
	if (skill == LF_SKILL_NONE || !LF_IS_PLAYER(self->target))
		return;
	player = LF_PLAYER(self->target);
	if (skill == LF_SKILL_ETIQUETTE || skill == LF_SKILL_STREETWISE) {
		chance = lf_entity_get_skill(self->target, skill) / 10;
		chance += lf_entity_get_attribute(self->target, LF_ATTRIBUTE_PERSONALITY) / 5;
	} else {
		chance = lf_entity_get_skill(self->target, skill);
		chance += lf_entity_get_attribute(self->target, LF_ATTRIBUTE_PERSONALITY) / 10;
	}
	chance += lf_player_is_weapon_ready(player) ? -25 : 10;
	/* G9: the language's master (Etiquette and Streetwise too) is heard more often */
	if (get_session(self) != NULL && lf_mastery_get_for_session(get_session(self)) != NULL)
		chance += lf_mastery_get_perk_bonus(lf_mastery_get_for_session(get_session(self)), skill);
	if (lf_random_range(lf_entity_manager_get_random(manager), 0, 200) < chance) {
		g_autoptr(LfHookEvent) event = NULL;
		LfSession *session;

		lf_enemy_set_hostile(self->enemy, FALSE);
		lf_player_tally_skill(player, skill, 3);
		g_signal_emit(self, signals[SIGNAL_PACIFIED], 0, (gint)skill);
		/* M7 contract: enemy-pacified and DFU's languagePacified line */
		event = enemy_event(self, manager, LF_HOOK_ENEMY_PACIFIED);
		if (event != NULL) {
			lf_hook_event_set_string(event, "skill", lf_enum_to_nick(LF_TYPE_SKILL, (gint)skill));
			lf_hook_event_set_int(event, "chance", chance);
			lf_hook_bus_emit(lf_entity_manager_get_hooks(manager), event);
		}
		session = get_session(self);
		if (session != NULL) {
			g_autofree gchar *line = NULL;
			g_autofree gchar *skill_name = NULL;
			const gchar *who;
			gchar *c;

			/* the skill's nick as words ("streetwise", "dragonish") */
			skill_name = g_strdup(lf_enum_to_nick(LF_TYPE_SKILL, (gint)skill));
			for (c = skill_name; c != NULL && *c != '\0'; c++)
				if (*c == '-')
					*c = ' ';
			if (skill_name != NULL && skill_name[0] != '\0')
				skill_name[0] = g_ascii_toupper(skill_name[0]);
			who = lf_entity_get_name(entity);
			line = g_strdup_printf("%s pacified by %s skill.",
			                       who != NULL && *who != '\0' ? who : "Enemy",
			                       skill_name != NULL ? skill_name : "language");
			lf_session_post_message(session, line);
		}
	} else if (skill != LF_SKILL_ETIQUETTE && skill != LF_SKILL_STREETWISE) {
		lf_player_tally_skill(player, skill, 1);
	}
}

/*
 * sense:
 * DFU EnemySenses.FixedUpdate: the classic spawn box, target upkeep
 * (dead or no longer allowed targets are dropped, the secondary target
 * takes over), GetTargets every five system ticks while the player is
 * near or seen, then sight, hearing (only of a detected target), the
 * illusion block and the stealth check decide detection; a detected
 * target refreshes the last known position (the stealth check only
 * after 200 classic updates without sight), the predicted position and
 * the give-up timer.
 */
static void
sense(
	LfEnemyAi       *self,
	LfEntityManager *manager,
	gfloat           delta,
	gboolean         enhanced
){
	LfPlayer *player;
	gboolean infighting;
	gfloat feet[3];
	gfloat other[3];
	guint i;

	infighting = config_bool(manager, "enhancements-enemy-infighting");
	player = lf_entity_manager_get_player(manager);
	lf_entity_get_position(LF_ENTITY(self->enemy), feet);

	/* --- prediction clock --- */
	self->predict_timer += delta;
	self->predict_now = self->predict_timer >= PREDICTION_INTERVAL;
	if (self->predict_now)
		self->predict_timer = 0.0f;

	/* the spawn box is known from the first update on */
	if (!self->senses_started) {
		self->senses_started = TRUE;
		update_would_be_spawned(self, manager);
	}
	if (self->classic_tick) {
		update_would_be_spawned(self, manager);
		self->target_update_ticks += delta / SYSTEM_TIMER_TICK;

		/* a dead target, or one no longer allowed, is dropped */
		if (self->target != NULL &&
		    (lf_entity_is_dead(self->target) || !may_target(self, self->target, infighting)))
			g_clear_weak_pointer(&self->target);
		if (self->secondary != NULL &&
		    (lf_entity_is_dead(self->secondary) || !may_target(self, self->secondary, infighting)))
			g_clear_weak_pointer(&self->secondary);
		if (self->target == NULL) {
			self->has_last_known = FALSE;
			self->has_predicted = FALSE;
			self->last_distance = 0.0f;
			self->rate_of_approach = 0.0f;
			self->distance = 0.0f;
			if (self->secondary != NULL) {
				g_set_weak_pointer(&self->target, self->secondary);
				if (self->saw_secondary) {
					memcpy(self->last_known, self->secondary_position, sizeof(gfloat) * 3);
					self->has_last_known = TRUE;
				}
				self->aware_for_prediction = FALSE;
			}
		}
		/* the target's rate of approach (enhanced AI) */
		if (self->target != NULL && self->target == self->target_last_update) {
			if (enhanced)
				self->rate_of_approach = self->last_distance - self->distance;
		} else {
			self->last_distance = 0.0f;
			self->rate_of_approach = 0.0f;
		}
		if (self->target != NULL) {
			self->last_distance = self->distance;
			g_set_weak_pointer(&self->target_last_update, self->target);
		}
	}

	/* --- the player in sight while far (DFU playerInSight) --- */
	if (player != NULL && !self->would_be_spawned)
		self->player_in_sight = lf_enemy_ai_can_see(self, manager, LF_ENTITY(player));

	/* --- GetTargets every five system ticks --- */
	if (self->target_update_ticks > TARGET_UPDATE_TICKS) {
		self->target_update_ticks = 0.0f;
		/* M17: a commanded enemy's brain picks its targets */
		if (!self->commanded && (self->would_be_spawned || self->player_in_sight)) {
			LfEntity *previous;

			previous = self->target;
			get_targets(self, manager, enhanced);
			/* a new target's illusion counts at once */
			if (self->target != NULL && self->target != previous)
				self->blocked = blocked_by_illusion(self, manager);
			/* an enemy target without a target turns on this enemy */
			if (self->target != NULL && LF_IS_ENEMY(self->target)) {
				LfEnemyAi *other_ai;

				other_ai = lf_enemy_get_ai(LF_ENEMY(self->target));
				if (other_ai != NULL && other_ai->target == NULL)
					g_set_weak_pointer(&other_ai->target, LF_ENTITY(self->enemy));
			}
		}
	}
	if (self->target == NULL) {
		self->in_sight = FALSE;
		self->detected = FALSE;
		self->in_earshot = FALSE;
		return;
	}

	/* --- sight and hearing --- */
	lf_entity_get_position(self->target, other);
	self->distance = lf_entity_distance(feet, other);
	self->in_sight = lf_enemy_ai_can_see(self, manager, self->target);
	self->in_earshot = self->detected && !self->in_sight && can_hear(self, manager, self->target);
	if (self->classic_tick) {
		self->blocked = blocked_by_illusion(self, manager);
		if (self->last_had_los > 0)
			self->last_had_los--;
	}

	/* --- detection --- */
	if (!self->blocked && (self->in_sight || self->in_earshot)) {
		self->detected = TRUE;
		memcpy(self->last_known, other, sizeof(other));
		self->has_last_known = TRUE;
		self->last_had_los = GIVE_UP_TICKS;
	} else if (!self->blocked && stealth_check(self, manager)) {
		self->detected = TRUE;
		if (self->last_had_los <= 0 || !self->has_last_known) {
			memcpy(self->last_known, other, sizeof(other));
			self->has_last_known = TRUE;
		}
	} else {
		self->detected = FALSE;
	}
	if (!self->has_last_known) {
		self->has_predicted = FALSE;
		return;
	}

	/* --- prediction --- */
	if (!self->has_predicted || !enhanced) {
		memcpy(self->predicted, self->last_known, sizeof(gfloat) * 3);
		self->has_predicted = TRUE;
	}
	if (self->predict_now) {
		if (!self->blocked && self->in_sight) {
			if (self->aware_for_prediction) {
				for (i = 0; i < 3; i++)
					self->last_position_diff[i] = self->last_known[i] - self->old_last_known[i];
			}
			memcpy(self->old_last_known, self->last_known, sizeof(gfloat) * 3);
			self->aware_for_prediction = TRUE;
		} else {
			self->aware_for_prediction = FALSE;
		}
		if (enhanced) {
			gfloat speed;

			speed = ((gfloat)lf_entity_get_attribute(LF_ENTITY(self->enemy), LF_ATTRIBUTE_SPEED) +
			         WALK_BASE) * GLOBAL_SCALE;
			predict_next(self, manager, speed, self->predicted);
		}
	}
	if (!self->in_sight)
		self->distance = lf_entity_distance(feet, self->last_known);

	/* --- the first encounter with the player --- */
	if (self->detected && LF_IS_PLAYER(self->target)) {
		if (!self->encountered_player) {
			self->encountered_player = TRUE;
			try_pacify(self, manager);
		}
		/* librefall: a bark when the player is first noticed, so an
		 * ambush is heard (DFU only barks on its attract timer) */
		if (!self->barked && !mute_human_sounds(self)) {
			self->barked = TRUE;
			emit_sound(self, manager, "bark", lf_enemy_get_definition(self->enemy)->bark_sound,
			           feet, 1.0f);
		}
	}
}

/* ------------------------------------------------------------------ */
/* Motor: checks                                                        */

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
 * compares levels and may retreat for a while.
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
	LfEnemyAi *self,
	LfRandom  *random
){
	gfloat feet[3];

	self->do_strafe = lf_random_range(random, 0, 4) == 0;
	self->strafe_timer = lf_random_float_range(random, 1.0f, 2.0f);
	if (!self->do_strafe)
		return;
	self->strafe_left = lf_random_range(random, 0, 2) == 0;
	lf_entity_get_position(LF_ENTITY(self->enemy), feet);
	self->strafe_angle = atan2f(feet[0] - self->destination[0], feet[2] - self->destination[2]);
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

/* the sprite height (the controller's, DFU originalHeight) */
static gfloat
my_height(LfEnemyAi *self)
{
	return entity_height(LF_ENTITY(self->enemy));
}

/*
 * obstacle_check:
 * DFU ObstacleCheck: a thin capsule from 0.1388 of the height below the
 * centre up by half the (door-crouched) height, cast r / sqrt(2) along
 * @direction; here three rays from the axis at its bottom, middle and
 * top, as far as the cast capsule's far side reaches.  A door is no
 * obstacle (it is remembered when in front); other scene objects are.
 * A walker that hits something checks for a climbable upward slope.
 */
static void
obstacle_check(
	LfEnemyAi       *self,
	LfEntityManager *manager,
	const gfloat    *direction
){
	LfCollisionWorld *collision;
	gfloat feet[3];
	gfloat dir[3];
	gfloat centre_y;
	gfloat bottom;
	gfloat top;
	gfloat reach;
	gfloat height;
	guint k;

	self->obstacle = FALSE;
	self->upward_slope = FALSE;
	self->found_door = FALSE;
	collision = lf_entity_manager_get_collision_world(manager);
	if (collision == NULL)
		return;
	lf_entity_get_position(LF_ENTITY(self->enemy), feet);
	height = my_height(self);
	centre_y = feet[1] + height * 0.5f;
	bottom = centre_y - height * 0.1388f;
	top = bottom + MIN(height, DOOR_CROUCH_HEIGHT) * 0.5f;
	reach = LF_ENEMY_AI_RADIUS / G_SQRT2 + LF_ENEMY_AI_RADIUS * 0.5f;
	memcpy(dir, direction, sizeof(dir));
	normalise(dir);

	for (k = 0; k < 3; k++) {
		LfCollisionHit hit;
		gfloat origin[3];

		origin[0] = feet[0];
		origin[1] = bottom + (top - bottom) * (gfloat)k * 0.5f;
		origin[2] = feet[2];
		if (!lf_collision_world_raycast(collision, origin, dir, reach, &hit))
			continue;
		if (hit.object_load_id != LF_SCENE_OBJECT_LOAD_ID_NONE &&
		    find_door(self, manager, hit.object_load_id) != NULL) {
			gfloat door_point[3];

			self->found_door = TRUE;
			memcpy(door_point, hit.position, sizeof(door_point));
			if (within_yaw(LF_ENTITY(self->enemy), door_point, ATTACK_YAW_TOLERANCE)) {
				self->door = hit.object_load_id;
				self->door_distance = hit.distance;
			}
			continue;
		}
		self->obstacle = TRUE;
		break;
	}
	if (!self->obstacle || flies(self) || swims(self) || levitating(self))
		return;

	/* --- a climbable upward slope? --- */
	{
		gfloat up_dir[3];

		up_dir[0] = dir[0];
		up_dir[1] = dir[1] + 1.0f;
		up_dir[2] = dir[2];
		normalise(up_dir);
		bottom = centre_y - height * 0.25f;
		top = bottom + height * 0.75f;
		for (k = 0; k < 3; k++) {
			gfloat origin[3];

			origin[0] = feet[0];
			origin[1] = bottom + (top - bottom) * (gfloat)k * 0.5f;
			origin[2] = feet[2];
			if (lf_collision_world_raycast(collision, origin, up_dir, reach, NULL))
				return;
		}
		self->obstacle = FALSE;
		self->upward_slope = TRUE;
	}
}

/*
 * fall_check:
 * DFU FallCheck: walkers look for ground within half their height plus
 * 1.5 m one metre ahead.
 */
static void
fall_check(
	LfEnemyAi       *self,
	LfEntityManager *manager,
	const gfloat    *direction
){
	LfCollisionWorld *collision;
	gfloat origin[3];
	gfloat down[3] = { 0.0f, -1.0f, 0.0f };
	gfloat dir[3];
	gfloat height;

	self->fall_detected = FALSE;
	if (flies(self) || levitating(self) || swims(self) || self->obstacle || self->upward_slope ||
	    self->found_door)
		return;
	collision = lf_entity_manager_get_collision_world(manager);
	if (collision == NULL)
		return;
	memcpy(dir, direction, sizeof(dir));
	dir[1] = 0.0f;
	normalise(dir);
	height = my_height(self);
	lf_entity_get_position(LF_ENTITY(self->enemy), origin);
	origin[0] += dir[0];
	origin[1] += height * 0.5f;
	origin[2] += dir[2];
	self->fall_detected = !lf_collision_world_raycast(collision, origin, down, height + 1.5f, NULL);
}

/* rotates a horizontal direction by @degrees about the up axis
 * (Quaternion.AngleAxis, Unity's left-handed convention mirrored into
 * engine axes: positive is clockwise seen from above) */
static void
rotate_y(
	const gfloat *in,
	gfloat        degrees,
	gfloat       *out
){
	gfloat radians;
	gfloat c;
	gfloat s;
	gfloat x;
	gfloat z;

	radians = degrees * (gfloat)G_PI / 180.0f;
	c = cosf(radians);
	s = sinf(radians);
	x = in[0] * c + in[2] * s;
	z = -in[0] * s + in[2] * c;
	out[0] = x;
	out[1] = in[1];
	out[2] = z;
}

/*
 * find_detour:
 * DFU FindDetour: flyers and swimmers first try a bit up or down; then
 * 45 degree steps, in the direction found free at the first check (or
 * towards the destination), kept for 5 s and flipped after; the detour
 * point is two metres along the first free direction and followed for
 * 0.75 s.
 */
static void
find_detour(
	LfEnemyAi       *self,
	LfEntityManager *manager,
	const gfloat    *direction2d
){
	LfRandom *random;
	gfloat test[3];
	gfloat feet[3];
	gfloat angle;
	gboolean found_up_down;
	guint count;

	random = lf_entity_manager_get_random(manager);
	found_up_down = FALSE;
	memcpy(test, direction2d, sizeof(test));

	/* --- up or down first for those that can --- */
	if (flies(self) || swims(self) || levitating(self)) {
		gfloat multiplier;

		multiplier = lf_random_range(random, 0, 2) == 0 ? -0.3f : 0.3f;
		test[0] = direction2d[0];
		test[1] = direction2d[1] + multiplier;
		test[2] = direction2d[2];
		normalise(test);
		obstacle_check(self, manager, test);
		if (self->obstacle) {
			test[0] = direction2d[0];
			test[1] = direction2d[1] - multiplier;
			test[2] = direction2d[2];
			normalise(test);
			obstacle_check(self, manager, test);
		}
		if (!self->obstacle)
			found_up_down = TRUE;
	}

	/* --- which way round --- */
	if (!found_up_down && self->clock - self->last_stuck > DETOUR_RESET) {
		self->clockwise_timer = 0.0f;
		self->did_clockwise_check = FALSE;
	}
	if (!found_up_down && self->clockwise_timer <= 0.0f) {
		if (!self->did_clockwise_check) {
			angle = lf_random_range(random, 0, 2) == 0 ? 45.0f : -45.0f;
			rotate_y(direction2d, angle, test);
			obstacle_check(self, manager, test);
			fall_check(self, manager, test);
			if (!self->obstacle && !self->fall_detected) {
				self->checking_clockwise = angle > 0.0f;
			} else {
				angle = -angle;
				rotate_y(direction2d, angle, test);
				obstacle_check(self, manager, test);
				fall_check(self, manager, test);
				if (!self->obstacle && !self->fall_detected) {
					self->checking_clockwise = angle > 0.0f;
				} else {
					gfloat to_target[3];
					gfloat yaw_dir;
					gfloat yaw_target;

					/* both failed: the side the destination lies on */
					lf_entity_get_position(LF_ENTITY(self->enemy), feet);
					to_target[0] = self->destination[0];
					to_target[1] = feet[1];
					to_target[2] = self->destination[2];
					yaw_target = lf_entity_yaw_towards(feet, to_target);
					to_target[0] = feet[0] + direction2d[0];
					to_target[2] = feet[2] + direction2d[2];
					yaw_dir = lf_entity_yaw_towards(feet, to_target);
					self->checking_clockwise = lf_entity_angle_delta(yaw_target, yaw_dir) > 0.0f;
				}
			}
			self->clockwise_timer = DETOUR_PREFERENCE;
			self->did_clockwise_check = TRUE;
		} else {
			self->did_clockwise_check = FALSE;
			self->checking_clockwise = !self->checking_clockwise;
			self->clockwise_timer = DETOUR_PREFERENCE;
		}
	}

	/* --- the first free 45 degree step --- */
	if (!found_up_down) {
		angle = 0.0f;
		count = 0;
		do {
			angle += self->checking_clockwise ? 45.0f : -45.0f;
			rotate_y(direction2d, angle, test);
			obstacle_check(self, manager, test);
			fall_check(self, manager, test);
			count++;
		} while ((self->obstacle || self->fall_detected) && count <= 7);
	}

	lf_entity_get_position(LF_ENTITY(self->enemy), feet);
	self->detour_destination[0] = feet[0] + test[0] * 2.0f;
	self->detour_destination[1] = feet[1] + test[1] * 2.0f;
	self->detour_destination[2] = feet[2] + test[2] * 2.0f;
	if (self->avoid_timer <= 0.0f)
		self->avoid_timer = DETOUR_TIME;
	self->last_stuck = self->clock;
}

/*
 * clear_path_to:
 * DFU ClearPathToPosition: no obstacle or drop straight ahead and a
 * thin sphere cast from the centre towards @location meets nothing of
 * the world within @distance (the target itself is no obstacle).
 */
static gboolean
clear_path_to(
	LfEnemyAi       *self,
	LfEntityManager *manager,
	const gfloat    *location,
	gfloat           distance
){
	LfCollisionWorld *collision;
	gfloat centre[3];
	gfloat aim[3];
	gfloat direction[3];
	gfloat direction2d[3];
	gfloat length;
	guint i;

	entity_centre(LF_ENTITY(self->enemy), centre);
	memcpy(aim, location, sizeof(aim));
	if (self->target != NULL)
		aim[1] += entity_height(self->target) * 0.5f;
	for (i = 0; i < 3; i++)
		direction[i] = aim[i] - centre[i];
	length = sqrtf(direction[0] * direction[0] + direction[1] * direction[1] +
	               direction[2] * direction[2]);
	if (length < 1e-4f)
		return TRUE;
	normalise(direction);
	direction2d[0] = direction[0];
	direction2d[1] = 0.0f;
	direction2d[2] = direction[2];
	normalise(direction2d);
	obstacle_check(self, manager, direction2d);
	fall_check(self, manager, direction2d);
	if (self->obstacle || self->fall_detected)
		return FALSE;
	collision = lf_entity_manager_get_collision_world(manager);
	if (collision == NULL)
		return TRUE;
	return !lf_collision_world_raycast(collision, centre, direction, MIN(distance, length), NULL);
}

/* ------------------------------------------------------------------ */
/* Motor: walk-grid paths (librefall)                                   */

/*
 * frees a path budget with its manager: the leader's weak pointer goes
 * first, else the leading AI, disposed after the manager (a session
 * dropped while its enemies live on), would clear freed memory
 */
static void
path_budget_free(gpointer data)
{
	PathBudget *budget;

	budget = (PathBudget *)data;
	g_clear_weak_pointer(&budget->leader);
	g_free(budget);
}

/* the path budget of @manager; the first AI to ask leads the refills */
static PathBudget *
path_budget(
	LfEnemyAi       *self,
	LfEntityManager *manager
){
	PathBudget *budget;

	budget = (PathBudget *)g_object_get_data(G_OBJECT(manager), PATH_BUDGET_KEY);
	if (budget == NULL) {
		budget = g_new0(PathBudget, 1);
		budget->tokens = PATH_BUDGET_MAX;
		g_object_set_data_full(G_OBJECT(manager), PATH_BUDGET_KEY, budget, path_budget_free);
	}
	if (budget->leader == NULL)
		g_set_weak_pointer(&budget->leader, self);
	return budget;
}

/* the navigator of the space (grid or mesh), NULL when pathing does not apply */
static LfNavigator *
nav_grid(
	LfEnemyAi       *self,
	LfEntityManager *manager
){
	g_autoptr(GError) error = NULL;
	LfCollisionWorld *collision;
	LfWorld *world;
	LfNavigator *grid;

	if (swims(self) || !config_bool_default(manager, "enhancements-enemy-pathfinding", TRUE))
		return NULL;
	collision = lf_entity_manager_get_collision_world(manager);
	if (collision == NULL)
		return NULL;
	world = lf_entity_manager_get_world(manager);
	if (world == NULL)
		return lf_navigator_lookup(collision, NULL);
	if (lf_world_get_collision(world) != collision)
		return lf_navigator_lookup(collision, NULL);
	grid = lf_navigator_ensure_for_world(world, &error);
	if (error != NULL)
		g_debug("enemy ai: navigation: %s", error->message);
	return grid;
}

/* doors on paths: open ones, or closed unlocked ones the enemy can open */
typedef struct {
	LfEnemyAi       *self;
	LfEntityManager *manager;
} DoorQuery;

static gboolean
door_passable(
	guint64  load_id,
	gpointer user_data
){
	DoorQuery *query;
	LfActionSystem *actions;
	LfSceneObject *door;

	query = (DoorQuery *)user_data;
	door = find_door(query->self, query->manager, load_id);
	if (door == NULL)
		return FALSE;
	actions = get_actions(query->self, query->manager);
	if (lf_action_system_is_open(actions, door))
		return TRUE;
	return lf_enemy_get_definition(query->self->enemy)->can_open_doors &&
	       lf_action_system_get_door_lock(actions, door) == 0;
}

static void
clear_path(LfEnemyAi *self)
{
	g_array_set_size(self->path, 0);
	self->path_index = 0;
	self->following_path = FALSE;
}

/*
 * plan_path:
 * A walk-grid path from the enemy to @goal, within the manager's
 * budget.  FALSE when there is no grid, no budget or no path.
 */
static gboolean
plan_path(
	LfEnemyAi       *self,
	LfEntityManager *manager,
	const gfloat    *goal
){
	g_autoptr(GError) error = NULL;
	g_autofree gfloat *points = NULL;
	PathBudget *budget;
	LfNavigator *grid;
	DoorQuery query;
	gfloat feet[3];
	guint expanded;
	guint n_floats;

	grid = nav_grid(self, manager);
	if (grid == NULL)
		return FALSE;
	budget = path_budget(self, manager);
	if (budget->tokens <= 0.0f)
		return FALSE;
	lf_entity_get_position(LF_ENTITY(self->enemy), feet);
	if ((flies(self) || levitating(self)) && !lf_navigator_project(grid, feet, NULL)) {
		gfloat ground;
		LfCollisionWorld *collision;

		/* a flyer plans from the floor below it */
		collision = lf_entity_manager_get_collision_world(manager);
		if (collision != NULL && lf_collision_world_probe_ground(collision, feet, 16.0f, &ground))
			feet[1] = ground;
	}
	query.self = self;
	query.manager = manager;
	points = lf_navigator_find_path(grid, feet, goal, 0, door_passable, &query, &expanded,
	                                &n_floats, &error);
	budget->tokens -= (gfloat)MAX(expanded, 1u);
	/* M7 contract: enemy-path for debugging overlays and mods */
	{
		g_autoptr(LfHookEvent) event = NULL;

		event = enemy_event(self, manager, LF_HOOK_ENEMY_PATH);
		if (event != NULL) {
			lf_hook_event_set_int(event, "waypoints", points != NULL ? (gint64)(n_floats / 3) : 0);
			lf_hook_event_set_int(event, "expanded", (gint64)expanded);
			lf_hook_event_set_boolean(event, "found", points != NULL);
			lf_hook_bus_emit(lf_entity_manager_get_hooks(manager), event);
		}
	}
	memcpy(self->path_goal, goal, sizeof(gfloat) * 3);
	self->replan_timer = PATH_REPLAN;
	g_array_set_size(self->path, 0);
	self->path_index = 0;
	if (points == NULL)
		return FALSE;
	g_array_append_vals(self->path, points, n_floats);
	self->paths_found++;
	self->path_progress_timer = PATH_STUCK_TIME;
	self->path_best = G_MAXFLOAT;
	return TRUE;
}

/*
 * start_climb:
 * The gaps unit (G2): the walker at @feet mounts the ladder whose end
 * near it is @from and climbs to @to.  The climb is kinematic, like
 * Daggerfall Unity's climbing motor holding the body to the wall: up
 * (or, from the top, over the edge to the ladder and down) and then off
 * onto the floor nearest the far end.
 */
static void
start_climb(
	LfEnemyAi    *self,
	LfNavigator  *navigator,
	const gfloat *feet,
	const gfloat *from,
	const gfloat *to
){
	gfloat exit[3];
	gfloat *p;

	if (!lf_navigator_project_near(navigator, to, NULL, CLIMB_EXIT_RADIUS, exit))
		memcpy(exit, to, sizeof(exit));
	p = self->climb_points;
	if (to[1] > from[1]) {
		/* up: straight up where it stands, then onto the ledge */
		p[0] = feet[0];
		p[1] = to[1] + 0.05f;
		p[2] = feet[2];
		memcpy(p + 3, exit, sizeof(exit));
		self->climb_n = 2;
	} else {
		/* down: over the edge to the ladder, down it, off at the foot */
		p[0] = from[0];
		p[1] = feet[1];
		p[2] = from[2];
		p[3] = from[0];
		p[4] = to[1];
		p[5] = from[2];
		memcpy(p + 6, exit, sizeof(exit));
		self->climb_n = 3;
	}
	self->climb_i = 0;
	self->climbing = TRUE;
	self->velocity_y = 0.0f;
}

/* one update on a ladder: along the climb's legs at CLIMB_SPEED; off the
 * ladder it stands on the floor again */
static void
climb_step(
	LfEnemyAi *self,
	gfloat     delta
){
	LfEntity *entity;
	gfloat feet[3];
	gfloat budget;

	entity = LF_ENTITY(self->enemy);
	lf_entity_get_position(entity, feet);
	budget = CLIMB_SPEED * delta;
	while (budget > 1e-6f && self->climb_i < self->climb_n) {
		const gfloat *point;
		gfloat d;
		guint k;

		point = self->climb_points + self->climb_i * 3;
		d = lf_entity_distance(feet, point);
		if (d <= budget) {
			memcpy(feet, point, sizeof(feet));
			budget -= d;
			self->climb_i++;
			continue;
		}
		for (k = 0; k < 3; k++)
			feet[k] += (point[k] - feet[k]) * budget / d;
		budget = 0.0f;
	}
	lf_entity_set_position(entity, feet);
	self->moving = TRUE;
	if (self->climb_i >= self->climb_n) {
		self->climbing = FALSE;
		self->climbs++;
		self->grounded = TRUE;
		self->velocity_y = 0.0f;
		self->path_progress_timer = PATH_STUCK_TIME;
		self->path_best = G_MAXFLOAT;
	}
}

/*
 * ladder_ahead:
 * The gaps unit (G2): with ai.climb-ladders the path's next leg may be a
 * ladder of the navigation mesh; the walker within LADDER_REACH of its
 * near end mounts it (the path goes on after the far end).  TRUE when a
 * climb started.
 */
static gboolean
ladder_ahead(
	LfEnemyAi       *self,
	LfEntityManager *manager,
	const gfloat    *feet
){
	LfNavigator *navigator;
	LfNavMesh *mesh;
	const gfloat *points;
	guint count;
	guint i;

	if (flies(self) || levitating(self) || swims(self))
		return FALSE;
	navigator = nav_grid(self, manager);
	if (navigator == NULL || !LF_IS_NAV_MESH(navigator))
		return FALSE;
	mesh = LF_NAV_MESH(navigator);
	if (!lf_nav_mesh_get_ladders_enabled(mesh))
		return FALSE;
	points = (const gfloat *)(gpointer)self->path->data;
	count = self->path->len / 3;
	i = self->path_index;
	/* the walker heads for a ladder's end and the next point is the other */
	if (i + 1 < count && lf_nav_mesh_is_ladder_leg(mesh, points + i * 3, points + (i + 1) * 3) &&
	    lf_entity_distance_xz(feet, points + i * 3) <= LADDER_REACH &&
	    fabsf(feet[1] - points[i * 3 + 1]) <= 1.5f) {
		start_climb(self, navigator, feet, points + i * 3, points + (i + 1) * 3);
		self->path_index = i + 2;
		return TRUE;
	}
	/* it reached the near end already and heads for the far one */
	if (i > 0 && i < count && lf_nav_mesh_is_ladder_leg(mesh, points + (i - 1) * 3, points + i * 3) &&
	    lf_entity_distance_xz(feet, points + (i - 1) * 3) <= LADDER_REACH &&
	    fabsf(feet[1] - points[(i - 1) * 3 + 1]) <= 1.5f) {
		start_climb(self, navigator, feet, points + (i - 1) * 3, points + i * 3);
		self->path_index = i + 1;
		return TRUE;
	}
	return FALSE;
}

/*
 * follow_path:
 * The next waypoint towards @goal (planned or replanned when the goal
 * moved, the replan timer ran out or the enemy made no progress); FALSE
 * when there is none and DFU's search applies.
 */
static gboolean
follow_path(
	LfEnemyAi       *self,
	LfEntityManager *manager,
	const gfloat    *goal,
	gfloat          *out
){
	gfloat feet[3];
	gfloat *waypoint;
	gfloat distance;
	gboolean stuck;
	guint count;

	lf_entity_get_position(LF_ENTITY(self->enemy), feet);
	count = self->path->len / 3;

	/*
	 * --- stuck: no half metre of progress in PATH_STUCK_TIME while
	 * following.  The capsule cannot take the next leg (a sill the
	 * samples missed, a too narrow gap): the grid forgets the link the
	 * enemy faces, for every enemy, and the path is planned anew ---
	 */
	stuck = FALSE;
	if (self->following_path && count > 0 && self->path_index < count &&
	    self->path_progress_timer <= 0.0f) {
		LfNavigator *grid;

		grid = nav_grid(self, manager);
		if (grid != NULL)
			lf_navigator_block(grid, feet, &g_array_index(self->path, gfloat, self->path_index * 3));
		stuck = TRUE;
		self->path_progress_timer = PATH_STUCK_TIME;
	}

	/* --- a plan: none yet, used up, the goal moved (at most once per
	 * PATH_REPLAN) or stuck --- */
	if (count == 0 || self->path_index >= count || stuck ||
	    (self->replan_timer <= 0.0f && lf_entity_distance(goal, self->path_goal) > PATH_GOAL_MOVED)) {
		if (!stuck && count > 0 && self->path_index >= count &&
		    lf_entity_distance(goal, self->path_goal) <= PATH_GOAL_MOVED) {
			self->following_path = FALSE;
			return FALSE;   /* arrived; DFU's search takes over */
		}
		if (!plan_path(self, manager, goal)) {
			self->following_path = FALSE;
			return FALSE;
		}
		count = self->path->len / 3;
	}

	/* --- skip reached waypoints --- */
	while (self->path_index < count) {
		waypoint = &g_array_index(self->path, gfloat, self->path_index * 3);
		if (lf_entity_distance_xz(feet, waypoint) > PATH_ARRIVE ||
		    (!flies(self) && fabsf(feet[1] - waypoint[1]) > 1.5f))
			break;
		self->path_index++;
		self->path_best = G_MAXFLOAT;
		self->path_progress_timer = PATH_STUCK_TIME;
	}
	if (self->path_index >= count) {
		self->following_path = FALSE;
		return FALSE;
	}

	/* --- the gaps unit (G2): a ladder on the way is climbed --- */
	if (ladder_ahead(self, manager, feet)) {
		self->following_path = TRUE;
		memcpy(out, self->climb_points + (self->climb_n - 1) * 3, sizeof(gfloat) * 3);
		return TRUE;
	}

	/* --- progress: half a metre towards the waypoint restarts the clock --- */
	waypoint = &g_array_index(self->path, gfloat, self->path_index * 3);
	distance = lf_entity_distance_xz(feet, waypoint);
	if (distance < self->path_best - 0.5f || self->path_best == G_MAXFLOAT) {
		self->path_best = distance;
		self->path_progress_timer = PATH_STUCK_TIME;
	}
	memcpy(out, waypoint, sizeof(gfloat) * 3);
	if (flies(self) || levitating(self))
		out[1] += PATH_FLYER_LIFT;
	self->following_path = TRUE;
	return TRUE;
}

/* ------------------------------------------------------------------ */
/* Motor: moving                                                        */

/*
 * move:
 * Moves the enemy by @motion (metres this update): capsule
 * move-and-slide through the collision world, or a plain translation
 * without one.  Walkers (and falling flyers) get gravity, slow falling
 * a steady 1 m/s.  Returns the horizontal distance travelled.
 */
static gfloat
move(
	LfEnemyAi       *self,
	LfEntityManager *manager,
	const gfloat    *motion,
	gboolean         airborne,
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
	if (!airborne) {
		if (has_flag(entity, LF_ENTITY_EFFECT_FLAGS_SLOW_FALLING) && !self->grounded) {
			self->velocity_y = -SLOW_FALL_SPEED;
		} else {
			self->velocity_y -= GRAVITY * delta;
		}
		step[1] = self->velocity_y * delta;
	}

	collision = lf_entity_manager_get_collision_world(manager);
	if (collision == NULL) {
		if (!airborne)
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
	                                airborne ? 0.0f : STEP_HEIGHT, MAX_SLOPE, &result);
	self->grounded = result.grounded;
	if (result.grounded || result.hit_ceiling)
		self->velocity_y = 0.0f;
	lf_entity_set_position(entity, result.position);
	return lf_entity_distance_xz(feet, result.position);
}

/*
 * water_move:
 * DFU WaterMove: an aquatic enemy only moves below the water surface
 * and never rises within 100 DF units (2.5 m, centre) of it; without
 * known water it does not move.
 */
static gfloat
water_move(
	LfEnemyAi       *self,
	LfEntityManager *manager,
	gfloat          *motion,
	gfloat           delta
){
	gfloat centre[3];

	entity_centre(LF_ENTITY(self->enemy), centre);
	if (self->water_level == LF_ENEMY_AI_NO_WATER && !self->water_probed) {
		self->water_level = probe_water(manager, centre);
		self->water_probed = TRUE;
	}
	if (self->water_level == LF_ENEMY_AI_NO_WATER || centre[1] >= self->water_level)
		return 0.0f;
	if (motion[1] > 0.0f && centre[1] + 100.0f * GLOBAL_SCALE >= self->water_level)
		motion[1] = 0.0f;
	return move(self, manager, motion, TRUE, delta);
}

/* the predicted target's centre height (DFU positions are centres) */
static gfloat
target_centre_y(LfEnemyAi *self)
{
	return self->predicted[1] + (self->target != NULL ? entity_height(self->target) * 0.5f : 0.0f);
}

/* DFU TargetIsWithinPitchAngle: the predicted target within @angle
 * degrees above or below the enemy's level heading */
static gboolean
target_within_pitch(
	LfEnemyAi *self,
	gfloat     angle
){
	gfloat centre[3];
	gfloat horizontal;
	gfloat vertical;

	entity_centre(LF_ENTITY(self->enemy), centre);
	horizontal = lf_entity_distance_xz(centre, self->predicted);
	vertical = target_centre_y(self) - centre[1];
	return atan2f(fabsf(vertical), horizontal) * 180.0f / (gfloat)G_PI < angle;
}

/* DFU TargetIsAbove: the predicted target above the enemy's centre */
static gboolean
target_above(LfEnemyAi *self)
{
	gfloat centre[3];

	entity_centre(LF_ENTITY(self->enemy), centre);
	return target_centre_y(self) > centre[1];
}

/* a free fall below: ground within @distance under the centre */
static gboolean
ground_within(
	LfEnemyAi       *self,
	LfEntityManager *manager,
	gfloat           distance
){
	LfCollisionWorld *collision;
	gfloat centre[3];
	gfloat down[3] = { 0.0f, -1.0f, 0.0f };

	collision = lf_entity_manager_get_collision_world(manager);
	if (collision == NULL) {
		gfloat feet[3];

		/* without a world the floor is y = 0 */
		lf_entity_get_position(LF_ENTITY(self->enemy), feet);
		return feet[1] + my_height(self) * 0.5f <= distance;
	}
	entity_centre(LF_ENTITY(self->enemy), centre);
	return lf_collision_world_raycast(collision, centre, down, distance, NULL);
}

/*
 * attempt_move:
 * DFU AttemptMove: turn first (classic AI, or a target out of sight,
 * turns in place); flyers do not dive near the floor; with enhanced AI
 * enemies do not move right under or over their target (flyers and
 * swimmers change height instead, walkers pause or back off); then an
 * obstacle or drop ahead starts a detour, otherwise the move.
 */
static void
attempt_move(
	LfEnemyAi       *self,
	LfEntityManager *manager,
	const gfloat    *direction_in,
	gfloat           speed,
	gboolean         back_away,
	gboolean         strafe,
	gfloat           strafe_distance,
	gboolean         enhanced,
	gfloat           delta
){
	LfEntity *entity;
	gfloat feet[3];
	gfloat direction[3];
	gfloat direction2d[3];
	gfloat motion[3];
	gfloat moved;
	gboolean airborne;
	guint i;

	entity = LF_ENTITY(self->enemy);
	lf_entity_get_position(entity, feet);
	airborne = flies(self) || swims(self) || levitating(self);
	memcpy(direction, direction_in, sizeof(direction));
	if (!back_away && !strafe) {
		self->pursuing = TRUE;
		self->retreating = FALSE;
	} else {
		self->retreating = TRUE;
		self->pursuing = FALSE;
	}

	/* --- turn --- */
	if (!within_yaw(entity, self->destination, MOVE_YAW_TOLERANCE)) {
		turn_towards(self, lf_entity_yaw_towards(feet, self->destination));
		if (!enhanced || !self->in_sight)
			return;
	}

	if (back_away) {
		for (i = 0; i < 3; i++)
			direction[i] = -direction[i];
	}
	if (strafe) {
		gfloat aim[3];

		aim[0] = self->destination[0] + sinf(self->strafe_angle) * strafe_distance;
		aim[1] = feet[1];
		aim[2] = self->destination[2] + cosf(self->strafe_angle) * strafe_distance;
		for (i = 0; i < 3; i++)
			direction[i] = aim[i] - feet[i];
		if (lf_entity_distance_xz(aim, feet) <= 0.2f)
			self->strafe_angle += self->strafe_left ? 1.0f : -1.0f;
		normalise(direction);
	}

	/* --- flyers stay off the floor in combat --- */
	if (flies(self) && self->avoid_timer <= 0.0f && direction[1] < 0.0f &&
	    ground_within(self, manager, my_height(self) * 0.5f + 1.0f))
		direction[1] = 0.1f;

	for (i = 0; i < 3; i++)
		motion[i] = direction[i] * speed;

	/* --- enhanced AI: not right under or over the target --- */
	if (!back_away && enhanced && self->avoid_timer <= 0.0f && self->has_predicted) {
		gboolean within;

		within = target_within_pitch(self, 45.0f);
		if (!self->pause_pursuit && !within) {
			if (airborne) {
				motion[0] = 0.0f;
				motion[2] = 0.0f;
				motion[1] = target_above(self) ? speed : -speed * 0.5f;
			} else if (target_above(self) && self->change_state_timer <= 0.0f) {
				set_change_state_timer(self, lf_entity_manager_get_random(manager), enhanced);
				self->pause_pursuit = TRUE;
			}
		} else if (within) {
			self->pause_pursuit = FALSE;
			self->backing_up = FALSE;
		}
		if (self->pause_pursuit) {
			if (target_above(self) && !target_within_pitch(self, 55.0f) &&
			    (self->change_state_timer <= 0.0f || self->backing_up)) {
				gfloat forward_x;
				gfloat forward_z;

				lf_entity_yaw_forward(lf_entity_get_yaw(entity), &forward_x, &forward_z);
				motion[0] = -forward_x * speed * 0.75f;
				motion[1] = 0.0f;
				motion[2] = -forward_z * speed * 0.75f;
				self->backing_up = TRUE;
			} else {
				self->backing_up = FALSE;
				return;
			}
		}
	}

	set_change_state_timer(self, lf_entity_manager_get_random(manager), enhanced);

	/* --- something in the way? --- */
	direction2d[0] = direction[0];
	direction2d[1] = airborne ? direction[1] : 0.0f;
	direction2d[2] = direction[2];
	if (!airborne)
		normalise(direction2d);
	obstacle_check(self, manager, direction2d);
	fall_check(self, manager, direction2d);
	/*
	 * librefall: a walk-grid leg is known to be clear and over ground,
	 * so a wall grazed at a corner starts no detour (the doors the
	 * check found still open); a leg that makes no progress is
	 * replanned instead
	 */
	if (self->following_path && !strafe && !back_away && self->avoid_timer <= 0.0f) {
		self->obstacle = FALSE;
		self->fall_detected = FALSE;
	}
	if (self->fall_detected || self->obstacle) {
		if (!strafe && !back_away)
			find_detour(self, manager, direction2d);
		return;
	}

	/* --- clear to move --- */
	for (i = 0; i < 3; i++)
		motion[i] *= delta;
	if (!airborne)
		motion[1] = 0.0f;
	if (swims(self))
		moved = water_move(self, manager, motion, delta);
	else
		moved = move(self, manager, motion, airborne, delta);
	self->moving = moved > 1e-4f || (airborne && fabsf(motion[1]) > 1e-5f);
}

/*
 * get_destination:
 * DFU GetDestination: the detour point while detouring; the predicted
 * target when the way is clear (or it is seen by an archer or caster;
 * flyers and slaughterfish aim at the top of the target); otherwise a
 * walk-grid path to the predicted position (librefall), and failing
 * that DFU's search: the last known position pushed further along the
 * target's last movement each time the enemy gets there.
 */
static void
get_destination(
	LfEnemyAi       *self,
	LfEntityManager *manager
){
	const LfMobileEnemy *definition;
	gfloat feet[3];
	gfloat previous;
	gfloat waypoint[3];
	gboolean grid_first;

	definition = lf_enemy_get_definition(self->enemy);
	lf_entity_get_position(LF_ENTITY(self->enemy), feet);
	previous = self->has_destination ? lf_entity_distance(self->destination, feet) : 30.0f;
	/*
	 * librefall: with a walk grid an unseen target is followed along
	 * the grid; DFU's clear-path test (a ray towards it) also passes
	 * over drops and through openings a walker cannot take
	 */
	grid_first = !self->in_sight && !swims(self) && nav_grid(self, manager) != NULL &&
	             lf_entity_distance(feet, self->predicted) > LF_ENEMY_AI_MELEE_RANGE;
	if (self->avoid_timer > 0.0f) {
		memcpy(self->destination, self->detour_destination, sizeof(gfloat) * 3);
	} else if ((!grid_first && clear_path_to(self, manager, self->predicted, previous)) ||
	           (self->in_sight && (definition->has_ranged_combat ||
	                               lf_entity_get_magicka(LF_ENTITY(self->enemy)) > 0))) {
		memcpy(self->destination, self->predicted, sizeof(gfloat) * 3);
		if (flies(self) || levitating(self) ||
		    (swims(self) && lf_enemy_get_mobile_id(self->enemy) == ID_SLAUGHTERFISH)) {
			if (self->target != NULL)
				self->destination[1] += entity_height(self->target) -
				                        my_height(self) * 0.5f;
		}
		self->search_mult = 0;
		self->following_path = FALSE;
	} else if (self->order.tactic != LF_ENEMY_TACTIC_NONE && self->order.has_goal) {
		/*
		 * M12: a foe walking a tactic's goal (the ring, a recovery, a
		 * flight, cover) has its way planned by tactic_move(); a pursuit
		 * path to the target here would spend the path budget and be
		 * thrown away every update
		 */
		memcpy(self->destination, self->predicted, sizeof(gfloat) * 3);
		self->search_mult = 0;
	} else if (follow_path(self, manager, self->predicted, waypoint)) {
		memcpy(self->destination, waypoint, sizeof(gfloat) * 3);
		self->search_mult = 0;
	} else {
		gfloat diff[3];
		gfloat search[3];
		guint i;

		memcpy(diff, self->last_position_diff, sizeof(diff));
		normalise(diff);
		for (i = 0; i < 3; i++)
			search[i] = self->last_known[i] + diff[i] * (gfloat)self->search_mult;
		if (self->search_mult <= 10 &&
		    lf_entity_distance(search, feet) <= (config_bool(manager, "enhancements-enhanced-combat-ai") ?
		                                         STOP_DISTANCE : LF_ENEMY_AI_MELEE_RANGE))
			self->search_mult++;
		memcpy(self->destination, search, sizeof(gfloat) * 3);
	}
	self->has_destination = TRUE;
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

/*
 * cast_spell:
 * DFU DoTouchSpell (@touch) and DoRangedAttack's spell branch:
 * lf_enemy_spells_try_cast() picks a fitting spell (none may fit) and
 * casts it; the sprite plays its spell animation.  Needs the session.
 */
static gboolean
cast_spell(
	LfEnemyAi       *self,
	LfEntityManager *manager,
	gboolean         touch
){
	g_autoptr(GError) error = NULL;
	LfSession *session;

	if (self->target == NULL || self->blocked ||
	    lf_spellbook_get_count(lf_entity_get_spellbook(LF_ENTITY(self->enemy))) == 0)
		return FALSE;
	session = get_session(self);
	if (session == NULL)
		return FALSE;
	if (!lf_enemy_spells_try_cast(self->enemy, session, self->target, &error)) {
		if (error != NULL)
			g_debug("enemy ai: spell: %s", error->message);
		return FALSE;
	}
	if (touch)
		reset_melee_timer(self, manager);
	else
		self->shot_pending = TRUE;
	return TRUE;
}

/* a touch spell would fit now (DFU CanCastTouchSpell, without casting) */
static gboolean
can_cast(
	LfEnemyAi       *self,
	LfEntityManager *manager
){
	if (self->target == NULL ||
	    lf_spellbook_get_count(lf_entity_get_spellbook(LF_ENTITY(self->enemy))) == 0 ||
	    get_session(self) == NULL)
		return FALSE;
	return lf_enemy_spells_choose(self->enemy, self->target, self->distance,
	                              lf_entity_manager_get_random(manager)) != NULL;
}

/* every entity an arrow can hit: the manager's living entities and the player */
static GPtrArray *
arrow_candidates(LfEntityManager *manager)
{
	GPtrArray *candidates;
	LfPlayer *player;
	guint count;
	guint i;

	candidates = g_ptr_array_new();
	count = lf_entity_manager_get_count(manager);
	for (i = 0; i < count; i++) {
		LfEntity *entity;

		entity = lf_entity_manager_get_entity(manager, i);
		if (entity != NULL && !lf_entity_is_dead(entity))
			g_ptr_array_add(candidates, entity);
	}
	player = lf_entity_manager_get_player(manager);
	if (player != NULL && !lf_entity_is_dead(LF_ENTITY(player)))
		g_ptr_array_add(candidates, player);
	return candidates;
}

/*
 * can_shoot_bow:
 * DFU CanShootBow / HasClearPathToShootProjectile: a bow and an
 * arrow's sphere from the centre to the predicted target meets the
 * target first (or nothing): no wall, no other entity in between.
 */
static gboolean
can_shoot_bow(
	LfEnemyAi       *self,
	LfEntityManager *manager
){
	g_autoptr(GPtrArray) candidates = NULL;
	LfCollisionWorld *collision;
	gfloat origin[3];
	gfloat aim[3];
	gfloat direction[3];
	gfloat length;
	gfloat target_hit;
	guint i;

	if (!lf_enemy_get_definition(self->enemy)->has_ranged_combat || self->target == NULL)
		return FALSE;
	entity_centre(LF_ENTITY(self->enemy), origin);
	entity_centre(self->target, aim);
	for (i = 0; i < 3; i++)
		direction[i] = aim[i] - origin[i];
	length = sqrtf(direction[0] * direction[0] + direction[1] * direction[1] +
	               direction[2] * direction[2]);
	if (length < 1e-4f)
		return TRUE;
	normalise(direction);
	collision = lf_entity_manager_get_collision_world(manager);
	target_hit = lf_casting_sweep_entity(self->target, origin, direction, ARROW_RADIUS, length + 1.0f);
	if (target_hit < 0.0f)
		target_hit = length;
	if (collision != NULL &&
	    lf_collision_world_raycast(collision, origin, direction, target_hit, NULL))
		return FALSE;
	/* M12 (ai.prop-cover): no clear shot through a large prop */
	if (lf_prop_cover_blocks(lf_entity_manager_get_config(manager), collision, origin, direction,
	                         target_hit, NULL))
		return FALSE;
	candidates = arrow_candidates(manager);
	for (i = 0; i < candidates->len; i++) {
		LfEntity *other;
		gfloat at;

		other = (LfEntity *)g_ptr_array_index(candidates, i);
		if (other == self->target || other == LF_ENTITY(self->enemy))
			continue;
		at = lf_casting_sweep_entity(other, origin, direction, ARROW_RADIUS, target_hit);
		if (at >= 0.0f && at < target_hit)
			return FALSE;
	}
	return TRUE;
}

/*
 * do_ranged_attack:
 * DFU DoRangedAttack: between the ranged distances, with the target
 * seen, detected and a clear shot (or a ranged spell): enhanced AI
 * strafes; facing the target at classic rate an archer draws its bow
 * one time in 32 (RangedAttack1, or 2 when it has one) and a caster
 * casts one time in 40; otherwise it turns.  TRUE when the ranged
 * branch took the turn.
 */
static gboolean
do_ranged_attack(
	LfEnemyAi       *self,
	LfEntityManager *manager,
	const gfloat    *direction,
	gfloat           speed,
	gfloat           distance,
	gboolean         one_shot,
	gboolean         enhanced,
	gfloat           delta
){
	const LfMobileEnemy *definition;
	LfMobileBillboard *billboard;
	LfRandom *random;
	gfloat feet[3];
	gboolean bow;
	gboolean in_range;

	if (self->distance <= LF_ENEMY_AI_MIN_RANGED_DISTANCE ||
	    self->distance >= LF_ENEMY_AI_MAX_RANGED_DISTANCE || !self->in_sight || !self->detected ||
	    self->blocked)
		return FALSE;
	definition = lf_enemy_get_definition(self->enemy);
	bow = can_shoot_bow(self, manager);
	in_range = bow || can_cast(self, manager);
	if (!in_range)
		return FALSE;

	random = lf_entity_manager_get_random(manager);
	if (enhanced && within_yaw(LF_ENTITY(self->enemy), self->destination, ATTACK_YAW_TOLERANCE) &&
	    self->strafe_timer <= 0.0f)
		strafe_decision(self, random);
	if (self->do_strafe && self->strafe_timer > 0.0f)
		attempt_move(self, manager, direction, speed / 4.0f, FALSE, TRUE, distance, enhanced, delta);

	if (self->classic_tick &&
	    within_yaw(LF_ENTITY(self->enemy), self->destination, ATTACK_YAW_TOLERANCE)) {
		if (!one_shot) {
			billboard = lf_enemy_get_billboard(self->enemy);
			if (definition->has_ranged_combat) {
				/* Random.value < 1/32 */
				if (lf_random_range(random, 0, 32) == 0) {
					LfMobileState state;

					state = definition->has_ranged_attack2 ? LF_MOBILE_STATE_RANGED_ATTACK2 :
					        LF_MOBILE_STATE_RANGED_ATTACK1;
					lf_mobile_billboard_set_state(billboard, state, 0);
				}
			} else if (lf_random_range(random, 0, LF_CASTING_ENEMY_RANGED_ODDS) == 0) {
				cast_spell(self, manager, FALSE);
			}
		}
	} else {
		lf_entity_get_position(LF_ENTITY(self->enemy), feet);
		turn_towards(self, lf_entity_yaw_towards(feet, self->destination));
	}
	return TRUE;
}

/*
 * do_touch_spell:
 * DFU DoTouchSpell: the target seen and detected within melee reach
 * (plus its rate of approach) once the melee timer ran out.
 */
static gboolean
do_touch_spell(
	LfEnemyAi       *self,
	LfEntityManager *manager
){
	if (!self->in_sight || !self->detected || self->melee_timer > 0.0f ||
	    self->distance > LF_ENEMY_AI_MELEE_RANGE + self->rate_of_approach)
		return FALSE;
	if (!self->classic_tick ||
	    lf_mobile_billboard_is_playing_one_shot(lf_enemy_get_billboard(self->enemy)))
		return FALSE;
	return cast_spell(self, manager, TRUE);
}

/* ------------------------------------------------------------------ */
/* Damage, blood, sounds of hits                                        */

/* DFU GetEnemyEntityWeightInClassicUnits */
gfloat
lf_enemy_ai_classic_weight_private(LfEnemy *enemy)
{
	const LfMobileEnemy *definition;
	LfItemCollection *items;
	gfloat weight;

	definition = lf_enemy_get_definition(enemy);
	items = lf_entity_get_items(LF_ENTITY(enemy));
	weight = items != NULL ? (gfloat)lf_item_collection_get_weight(items) * 4.0f : 0.0f;
	if (lf_entity_get_kind(LF_ENTITY(enemy)) == LF_ENTITY_KIND_MONSTER)
		weight += (gfloat)definition->weight;
	else if (lf_entity_get_gender(LF_ENTITY(enemy)) == LF_MOBILE_GENDER_FEMALE)
		weight += 240.0f;
	else
		weight += 350.0f;
	return weight;
}

/* a blood splash of @enemy's blood at @position (DFU EnemyBlood); needs
 * the session's melee, which keeps the splashes */
static void
show_blood(
	LfEnemyAi    *self,
	LfEnemy      *enemy,
	const gfloat *position
){
	LfSession *session;
	LfMelee *melee;

	session = get_session(self);
	if (session == NULL || lf_session_get_world(session) == NULL)
		return;
	melee = lf_session_get_melee(session);
	if (melee == NULL)
		return;
	lf_melee_spawn_blood(melee, lf_session_get_world(session),
	                     lf_enemy_get_definition(enemy)->blood_index, position);
}

/*
 * combat_voice:
 * DFU EnemySounds.PlayCombatVoice with DaggerfallEntity's race and
 * gender tables, for a race 1 .. 5 (Breton .. High Elf; a male High Elf
 * sounds like a Wood Elf).
 */
static void
combat_voice(
	LfEnemyAi       *self,
	LfEntityManager *manager,
	gboolean         attack,
	gboolean         heavy
){
	static const gint male_attack[] = { 390, 393, 396, 399, 405 };
	static const gint male_pain[] = { 391, 394, 397, 400, 406 };
	LfRandom *random;
	gboolean female;
	gint race;
	gint clip;

	if (!config_bool_default(manager, "enhancements-combat-voices", TRUE))
		return;
	random = lf_entity_manager_get_random(manager);
	if (self->voice_race == 0)
		self->voice_race = lf_random_range(random, 1, 6);
	race = CLAMP(self->voice_race, 1, 5);
	female = lf_entity_get_gender(LF_ENTITY(self->enemy)) == LF_MOBILE_GENDER_FEMALE &&
	         lf_enemy_get_mobile_id(self->enemy) != ID_CITY_WATCH;
	if (!female)
		clip = attack ? male_attack[race - 1] : male_pain[race - 1];
	else if (attack && race <= 3)
		clip = lf_random_range(random, 0, 3) == 0 ? 43 : (lf_random_range(random, 0, 2) == 0 ? 44 : 53);
	else if (attack)
		clip = lf_random_range(random, 0, 2) == 0 ? 55 : 56;
	else if (heavy)
		clip = 50;
	else
		clip = lf_random_range(random, 0, 2) == 0 ? 46 : 52;
	emit_sound(self, manager, "voice", clip, NULL, 1.0f);
}

/*
 * hit_enemy:
 * DFU ApplyDamageToNonPlayer for a damaging hit of @damage on another
 * enemy: its hit sound, a blood splash at its centre plus an eighth of
 * its height, knock-back, its combat voice (40 times in 100 for
 * humanoids), then the damage (which makes it hostile to the attacker
 * through #LfEnemy).
 */
static gint
hit_enemy(
	LfEnemyAi       *self,
	LfEntityManager *manager,
	LfEnemy         *target,
	LfItem          *weapon,
	gint             damage,
	const gfloat    *direction,
	LfDamageSource   source
){
	LfEnemyAi *target_ai;
	LfRandom *random;
	gfloat blood[3];
	gint clip;

	random = lf_entity_manager_get_random(manager);
	target_ai = lf_enemy_get_ai(target);
	clip = CLIP_HIT1 + (weapon != NULL ? lf_random_range(random, 0, 5) : lf_random_range(random, 2, 4));
	if (target_ai != NULL)
		emit_sound(target_ai, manager, "hit", clip, NULL, 1.0f);
	entity_centre(LF_ENTITY(target), blood);
	blood[1] += entity_height(LF_ENTITY(target)) / 8.0f;
	show_blood(self, target, blood);
	if (target_ai != NULL &&
	    (lf_entity_get_kind(LF_ENTITY(self->enemy)) == LF_ENTITY_KIND_CLASS ||
	     lf_enemy_get_definition(target)->weight > 0))
		lf_enemy_ai_apply_hit_knockback(target_ai, LF_ENTITY(self->enemy), damage, direction);
	if (target_ai != NULL && lf_entity_get_kind(LF_ENTITY(target)) == LF_ENTITY_KIND_CLASS &&
	    lf_random_range(random, 1, 101) <= 40)
		combat_voice(target_ai, manager, FALSE,
		             damage >= lf_entity_get_max_health(LF_ENTITY(target)) / 4);
	return lf_entity_damage(LF_ENTITY(target), damage, source, LF_ENTITY(self->enemy));
}

gboolean
lf_enemy_ai_play_pain_voice(
	LfEnemyAi *self,
	gboolean   heavy
){
	LfEntityManager *manager;

	g_return_val_if_fail(LF_IS_ENEMY_AI(self), FALSE);

	manager = self->manager;
	if (manager == NULL || self->enemy == NULL ||
	    lf_entity_get_kind(LF_ENTITY(self->enemy)) != LF_ENTITY_KIND_CLASS ||
	    lf_entity_is_dead(LF_ENTITY(self->enemy)))
		return FALSE;
	combat_voice(self, manager, FALSE, heavy);
	return TRUE;
}

/* the miss: a swing sound (DFU PlayMissSound), or the target's parry */
static void
miss_sound(
	LfEnemyAi       *self,
	LfEntityManager *manager,
	LfEntity        *target,
	LfItem          *weapon,
	gboolean         bow
){
	LfRandom *random;
	gboolean parries;

	random = lf_entity_manager_get_random(manager);
	parries = LF_IS_ENEMY(target) && lf_enemy_get_definition(LF_ENEMY(target))->parry_sounds;
	if (parries && (weapon != NULL || bow) && lf_enemy_get_ai(LF_ENEMY(target)) != NULL) {
		emit_sound(lf_enemy_get_ai(LF_ENEMY(target)), manager, "parry",
		           CLIP_PARRY1 + lf_random_range(random, 0, 9), NULL, 1.0f);
		return;
	}
	emit_sound(self, manager, "miss",
	           weapon != NULL ? lf_melee_swing_sound(lf_item_get_template_index(weapon)) : CLIP_SWING_HIGH,
	           NULL, 1.0f);
}

/*
 * strike:
 * The formulas for one melee hit or arrow of the enemy against
 * @target: hit and damage from lf_formulas_calculate_attack(); the
 * player tallies Dodging and takes the damage; another enemy gets
 * hit_enemy()'s treatment; a miss sounds.  Returns the damage done.
 */
static gint
strike(
	LfEnemyAi       *self,
	LfEntityManager *manager,
	LfEntity        *target,
	LfItem          *weapon,
	const gfloat    *direction,
	gboolean         bow,
	gboolean        *out_hit
){
	LfAttackResult result;
	LfEntity *me;
	LfDamageSource source;
	gint damage;

	me = LF_ENTITY(self->enemy);
	lf_formulas_calculate_attack(me, target, weapon, LF_SWING_DIRECTION_NONE, FALSE, 0.0f,
	                             lf_entity_manager_get_random(manager), &result);
	/* M17: a bot's aim error sends a share of its hits wide (one draw,
	 * only for commanded enemies with an error: classic rolls stay) */
	if (self->commanded && self->aim_error > 0.0f && result.hit && !bow &&
	    lf_random_float_range(lf_entity_manager_get_random(manager), 0.0f, 90.0f) < self->aim_error)
		result.hit = FALSE;
	if (LF_IS_PLAYER(target))
		lf_player_tally_skill(LF_PLAYER(target), LF_SKILL_DODGING, 1);
	if (bow)
		source = LF_DAMAGE_SOURCE_RANGED;
	else if (weapon != NULL || lf_entity_get_kind(me) == LF_ENTITY_KIND_CLASS)
		source = LF_DAMAGE_SOURCE_MELEE;
	else
		source = LF_DAMAGE_SOURCE_HAND_TO_HAND;
	damage = 0;
	*out_hit = result.hit;
	/* M12 (combat.poise): a staggered target takes more */
	if (self->opt_poise && result.hit && result.damage > 0)
		result.damage = (gint)((gfloat)result.damage * lf_poise_damage_scale(target) + 0.5f);
	/* G9: the wound-up technique lands with its weight (once) */
	if (result.hit && result.damage > 0 && self->technique != LF_WEAPON_TECHNIQUE_NONE)
		result.damage = MAX(1, (gint)((gfloat)result.damage *
		                              lf_weapon_technique_get_damage_scale(self->technique) + 0.5f));
	if (result.hit && result.damage > 0) {
		if (LF_IS_ENEMY(target))
			damage = hit_enemy(self, manager, LF_ENEMY(target), weapon, result.damage, direction,
			                   source);
		else
			damage = lf_entity_damage(target, result.damage, source, me);
	} else {
		miss_sound(self, manager, target, weapon, bow);
	}
	/* G9 (combat.wear): the blow wears the striker's weapon and the struck
	 * armour; the player hears what broke */
	if (self->opt_wear && damage > 0 && !bow) {
		g_autofree gchar *worn = NULL;

		worn = lf_combat_wear_blow(me, weapon, target, damage, result.body_part);
		if (worn != NULL && get_session(self) != NULL)
			lf_session_post_message(get_session(self), worn);
	}
	/* M12 (combat.poise): the blow wears the target's poise */
	if (self->opt_poise && damage > 0 && !lf_entity_is_dead(target))
		lf_poise_apply_blow(target, me, weapon, damage, bow,
		                    self->technique != LF_WEAPON_TECHNIQUE_NONE
		                    ? lf_weapon_technique_get_poise_scale(self->technique) : 1.0f);
	if (!bow && self->technique != LF_WEAPON_TECHNIQUE_NONE) {
		g_signal_emit(self, signals[SIGNAL_TECHNIQUE], 0, (gint)self->technique);
		self->technique = LF_WEAPON_TECHNIQUE_NONE;
	}
	return damage;
}

/* ------------------------------------------------------------------ */
/* Arrows                                                               */

/*
 * shoot_arrow:
 * DFU EnemyAttack.ShootBow at the ranged animation's hit frame: an
 * arrow from the centre towards where the target will be (the enhanced
 * prediction for the arrow's speed, else its centre) and the bow's
 * sound.
 */
static void
shoot_arrow(
	LfEnemyAi       *self,
	LfEntityManager *manager
){
	Arrow arrow;
	gfloat aim[3];
	gfloat direction[3];
	guint i;

	if (self->target == NULL)
		return;
	entity_centre(LF_ENTITY(self->enemy), arrow.position);
	if (config_bool(manager, "enhancements-enhanced-combat-ai") && self->has_last_known) {
		predict_next(self, manager, LF_ENEMY_AI_ARROW_SPEED, aim);
		aim[1] += entity_height(self->target) * 0.5f;
	} else {
		entity_centre(self->target, aim);
	}
	for (i = 0; i < 3; i++)
		direction[i] = aim[i] - arrow.position[i];
	normalise(direction);
	for (i = 0; i < 3; i++)
		arrow.velocity[i] = direction[i] * LF_ENEMY_AI_ARROW_SPEED;
	arrow.age = 0.0f;
	g_array_append_val(self->arrows, arrow);
	self->shot_pending = TRUE;
	emit_sound(self, manager, "arrow-shoot", CLIP_ARROW_SHOOT, arrow.position, 1.0f);
}

/*
 * give_arrow:
 * M7 (enemy AI lane request 10), DFU EnemyAttack.BowDamage: the arrow
 * that struck ends up in the target's inventory, one plain arrow.
 */
static void
give_arrow(
	LfEnemyAi *self,
	LfEntity  *target
){
	g_autoptr(LfItem) arrow = NULL;
	g_autoptr(GError) error = NULL;
	LfSession *session;

	session = get_session(self);
	if (session == NULL || lf_session_get_item_templates(session) == NULL ||
	    lf_entity_get_items(target) == NULL || lf_entity_is_dead(target))
		return;
	arrow = lf_item_builder_create_weapon(lf_session_get_item_templates(session), LF_ITEM_TEMPLATE_ARROW,
	                                      0, lf_entity_get_gender(target), lf_session_get_random(session),
	                                      &error);
	if (arrow == NULL) {
		g_debug("enemy ai: no arrow item: %s", error != NULL ? error->message : "?");
		return;
	}
	lf_item_set_stack_count(arrow, 1);
	lf_item_collection_add(lf_entity_get_items(target), arrow);
}

/*
 * step_arrows:
 * Flies every arrow: its sphere is swept along this update's segment
 * against the entities (not the shooter) and the world; the nearest
 * contact ends it (an entity takes DFU BowDamage), as does the end of
 * its lifespan.
 */
static void
step_arrows(
	LfEnemyAi       *self,
	LfEntityManager *manager,
	gfloat           delta
){
	g_autoptr(GPtrArray) candidates = NULL;
	g_autoptr(LfEnemyAi) hold = NULL;
	LfCollisionWorld *collision;
	guint i;

	if (self->arrows->len == 0)
		return;
	hold = (LfEnemyAi *)g_object_ref(self);
	collision = lf_entity_manager_get_collision_world(manager);
	candidates = arrow_candidates(manager);
	i = 0;
	while (i < self->arrows->len) {
		Arrow *arrow;
		LfCollisionHit hit;
		LfEntity *victim;
		gfloat direction[3];
		gfloat length;
		gfloat wall;
		gfloat nearest;
		guint k;

		arrow = &g_array_index(self->arrows, Arrow, i);
		arrow->age += delta;
		length = LF_ENEMY_AI_ARROW_SPEED * delta;
		for (k = 0; k < 3; k++)
			direction[k] = arrow->velocity[k] / LF_ENEMY_AI_ARROW_SPEED;

		/* --- the world and the entities along this step --- */
		wall = G_MAXFLOAT;
		if (collision != NULL &&
		    lf_collision_world_raycast(collision, arrow->position, direction, length, &hit))
			wall = hit.distance;
		/* M12 (ai.prop-cover): a large prop stops the arrow too */
		{
			gfloat prop;

			if (lf_prop_cover_blocks_missile(lf_entity_manager_get_config(manager), collision, arrow->position,
			                         direction, MIN(wall, length), &prop) && prop < wall) {
				wall = prop;
				for (k = 0; k < 3; k++)
					hit.position[k] = arrow->position[k] + direction[k] * prop;
			}
		}
		victim = NULL;
		nearest = MIN(wall, length);
		for (k = 0; k < candidates->len; k++) {
			LfEntity *other;
			gfloat at;

			other = (LfEntity *)g_ptr_array_index(candidates, k);
			if (other == LF_ENTITY(self->enemy) || lf_entity_is_dead(other))
				continue;
			at = lf_casting_sweep_entity(other, arrow->position, direction, ARROW_RADIUS, nearest);
			if (at >= 0.0f && at <= nearest) {
				nearest = at;
				victim = other;
			}
		}

		if (victim != NULL) {
			g_autoptr(LfEntity) target = NULL;
			gfloat at[3];
			gboolean landed;
			gint damage;

			for (k = 0; k < 3; k++)
				at[k] = arrow->position[k] + direction[k] * nearest;
			g_array_remove_index(self->arrows, i);
			target = (LfEntity *)g_object_ref(victim);
			emit_sound(self, manager, "arrow-hit", CLIP_ARROW_HIT, at, 1.0f);
			if (lf_entity_is_dead(LF_ENTITY(self->enemy)))
				continue;
			damage = strike(self, manager, target, right_hand(LF_ENTITY(self->enemy)), direction,
			                TRUE, &landed);
			give_arrow(self, target);
			g_signal_emit(self, signals[SIGNAL_ATTACKED], 0, target, damage, landed);
			continue;
		}
		if (wall <= length || arrow->age >= LF_ENEMY_AI_ARROW_LIFESPAN) {
			if (wall <= length)
				emit_sound(self, manager, "arrow-hit", CLIP_ARROW_HIT, hit.position, 1.0f);
			g_array_remove_index(self->arrows, i);
			continue;
		}
		for (k = 0; k < 3; k++)
			arrow->position[k] += direction[k] * length;
		i++;
	}
}

/* ------------------------------------------------------------------ */
/* Hit frames                                                           */

/*
 * on_attack_frame:
 * The billboard reached a hit frame.  Ranged animations shoot an arrow
 * (DFU ShootArrow).  The primary attack is DFU MeleeDamage: the target
 * must still be in sight and either point blank or within melee range
 * and in front; then strike().  Without a target in reach a bashing
 * enemy bashes its door; otherwise it misses.  Humanoids shout one time
 * in five (combat voices).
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
	LfItem *weapon;
	LfEntity *me;
	gfloat feet[3];
	gfloat target_feet[3];
	gfloat direction[3];
	gfloat distance;
	gboolean landed;
	gboolean in_reach;
	gint damage;

	(void)billboard;
	self = LF_ENEMY_AI(user_data);
	manager = self->manager;
	if (self->enemy == NULL || manager == NULL)
		return;
	me = LF_ENTITY(self->enemy);
	if (lf_entity_is_dead(me))
		return;
	if (state == LF_MOBILE_STATE_RANGED_ATTACK1 || state == LF_MOBILE_STATE_RANGED_ATTACK2) {
		if (lf_enemy_get_definition(self->enemy)->has_ranged_combat)
			shoot_arrow(self, manager);
		return;
	}
	if (state != LF_MOBILE_STATE_PRIMARY_ATTACK)
		return;
	weapon = right_hand(me);

	/* --- in reach? --- */
	in_reach = FALSE;
	if (self->target != NULL && self->has_last_known && !lf_entity_is_dead(self->target)) {
		target = (LfEntity *)g_object_ref(self->target);
		lf_entity_get_position(me, feet);
		lf_entity_get_position(target, target_feet);
		distance = lf_entity_distance(feet, target_feet);
		in_reach = lf_enemy_ai_can_see(self, manager, target) &&
		           (distance <= POINT_BLANK ||
		            (distance <= LF_ENEMY_AI_MELEE_RANGE &&
		             within_yaw(me, target_feet, HIT_YAW_TOLERANCE)));
	}
	if (in_reach) {
		lf_entity_yaw_forward(lf_entity_get_yaw(me), &direction[0], &direction[2]);
		direction[1] = 0.0f;
		damage = strike(self, manager, target, weapon, direction, FALSE, &landed);
		g_signal_emit(self, signals[SIGNAL_ATTACKED], 0, target, damage, landed);
	} else if (self->bashing && self->door != LF_SCENE_OBJECT_LOAD_ID_NONE &&
	           self->door_distance <= LF_ENEMY_AI_MELEE_RANGE) {
		LfSceneObject *door;
		LfActionSystem *actions;

		/* DFU AttemptBash: the door's lock against a d100 roll */
		door = find_door(self, manager, self->door);
		actions = get_actions(self, manager);
		if (door != NULL && actions != NULL && !lf_action_system_is_open(actions, door))
			lf_action_system_bash_door(actions, door,
			                           lf_random_dice100(lf_entity_manager_get_random(manager)), NULL);
	} else if (target != NULL) {
		miss_sound(self, manager, target, weapon, FALSE);
		g_signal_emit(self, signals[SIGNAL_ATTACKED], 0, target, 0, FALSE);
	}

	/* --- combat voices of humanoids --- */
	if (lf_entity_get_kind(me) == LF_ENTITY_KIND_CLASS &&
	    lf_random_range(lf_entity_manager_get_random(manager), 1, 101) <= 20)
		combat_voice(self, manager, TRUE, FALSE);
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

/* the target the enemy knows about: picked and located at least once */
LfEntity *
lf_enemy_ai_get_target(LfEnemyAi *self)
{
	g_return_val_if_fail(LF_IS_ENEMY_AI(self), NULL);

	return self->has_last_known ? self->target : NULL;
}

/* a forced target is known at once (scripts; DFU MakeEnemyHostileToAttacker) */
void
lf_enemy_ai_set_target(
	LfEnemyAi *self,
	LfEntity  *target
){
	g_return_if_fail(LF_IS_ENEMY_AI(self));
	g_return_if_fail(target == NULL || LF_IS_ENTITY(target));

	g_set_weak_pointer(&self->target, target);
	g_set_weak_pointer(&self->secondary, target);
	clear_path(self);
	if (target != NULL) {
		lf_entity_get_position(target, self->last_known);
		memcpy(self->old_last_known, self->last_known, sizeof(gfloat) * 3);
		memcpy(self->predicted, self->last_known, sizeof(gfloat) * 3);
		self->has_last_known = TRUE;
		self->has_predicted = TRUE;
		self->give_up = GIVE_UP_TICKS;
	} else {
		self->has_last_known = FALSE;
		self->has_predicted = FALSE;
		self->detected = FALSE;
		self->in_sight = FALSE;
	}
}

/*
 * lf_enemy_ai_respond_private:
 * A forced target with DFU's tripled GiveUpTimer: guards spawned out of
 * sight on the other side of a block would otherwise stand idle until
 * the player happened to walk into their senses (M6 acceptance fix).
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
	self->give_up = GIVE_UP_TICKS * 3;
}

/*
 * lf_enemy_ai_react_to_attacker:
 * DFU MakeEnemyHostileToAttacker.
 */
void
lf_enemy_ai_react_to_attacker(
	LfEnemyAi *self,
	LfEntity  *attacker
){
	g_return_if_fail(LF_IS_ENEMY_AI(self));
	g_return_if_fail(LF_IS_ENTITY(attacker));

	if (self->enemy == NULL || attacker == LF_ENTITY(self->enemy))
		return;
	/* M17: a commanded companion forgives its own side's blows */
	if (self->commanded && lf_entity_get_team(attacker) == LF_MOBILE_TEAM_PLAYER_ALLY &&
	    lf_entity_get_team(LF_ENTITY(self->enemy)) == LF_MOBILE_TEAM_PLAYER_ALLY)
		return;
	if (self->target == NULL || !self->has_last_known || !self->in_sight || self->distance > 2.0f)
		lf_enemy_ai_set_target(self, attacker);
	if (LF_IS_PLAYER(attacker)) {
		lf_enemy_set_hostile(self->enemy, TRUE);
		/* a former ally goes back to its own team */
		if (lf_entity_get_team(LF_ENTITY(self->enemy)) == LF_MOBILE_TEAM_PLAYER_ALLY)
			lf_entity_set_team(LF_ENTITY(self->enemy), lf_enemy_get_definition(self->enemy)->team);
	}
}

void
lf_enemy_ai_knockback(
	LfEnemyAi    *self,
	gfloat        speed,
	const gfloat *direction
){
	g_return_if_fail(LF_IS_ENEMY_AI(self));
	g_return_if_fail(direction != NULL);

	self->knockback_speed = MAX(speed, 0.0f);
	memcpy(self->knockback_direction, direction, sizeof(gfloat) * 3);
	normalise(self->knockback_direction);
}

gfloat
lf_enemy_ai_get_knockback(LfEnemyAi *self)
{
	g_return_val_if_fail(LF_IS_ENEMY_AI(self), 0.0f);

	return self->knockback_speed;
}

/*
 * lf_enemy_ai_apply_hit_knockback:
 * DFU's knock-back formula in classic units per second, divided by the
 * speed ratio into metres per second.
 */
gfloat
lf_enemy_ai_apply_hit_knockback(
	LfEnemyAi    *self,
	LfEntity     *attacker,
	gint          damage,
	const gfloat *direction
){
	gfloat weight;
	gfloat ten;
	gfloat two;
	gfloat amount;
	gfloat speed;

	g_return_val_if_fail(LF_IS_ENEMY_AI(self), 0.0f);
	g_return_val_if_fail(direction != NULL, 0.0f);

	if (self->enemy == NULL || damage <= 0 || self->knockback_speed > 5.0f / SPEED_RATIO)
		return 0.0f;
	/* M12 (combat.telegraphs): a foe winding up holds through a blow
	 * (Daggerfall Online's TELL1); its poise takes it instead */
	if (self->windup > 0.0f)
		return 0.0f;
	if (lf_enemy_get_definition(self->enemy)->weight <= 0 &&
	    (attacker == NULL || lf_entity_get_kind(attacker) != LF_ENTITY_KIND_CLASS) &&
	    lf_entity_get_kind(LF_ENTITY(self->enemy)) != LF_ENTITY_KIND_CLASS)
		return 0.0f;
	weight = MAX(lf_enemy_ai_classic_weight_private(self->enemy), 1.0f);
	ten = (gfloat)damage * 10.0f;
	two = (gfloat)damage * 2.0f;
	amount = ((ten - weight) * 256.0f) / (weight + ten) * two;
	speed = (ten / weight) * (two - (amount / 256.0f));
	speed /= SPEED_RATIO;
	speed = MAX(speed, 15.0f / SPEED_RATIO);
	lf_enemy_ai_knockback(self, speed, direction);
	return speed;
}

gboolean
lf_enemy_ai_is_moving(LfEnemyAi *self)
{
	g_return_val_if_fail(LF_IS_ENEMY_AI(self), FALSE);

	return self->moving;
}

gboolean
lf_enemy_ai_is_target_in_sight(LfEnemyAi *self)
{
	g_return_val_if_fail(LF_IS_ENEMY_AI(self), FALSE);

	return self->target != NULL && self->in_sight;
}

gboolean
lf_enemy_ai_is_target_detected(LfEnemyAi *self)
{
	g_return_val_if_fail(LF_IS_ENEMY_AI(self), FALSE);

	return self->target != NULL && self->detected;
}

gboolean
lf_enemy_ai_get_last_known_position(
	LfEnemyAi *self,
	gfloat    *out
){
	g_return_val_if_fail(LF_IS_ENEMY_AI(self), FALSE);
	g_return_val_if_fail(out != NULL, FALSE);

	if (!self->has_last_known)
		return FALSE;
	memcpy(out, self->last_known, sizeof(gfloat) * 3);
	return TRUE;
}

void
lf_enemy_ai_set_spawn_distance_type(
	LfEnemyAi *self,
	guint      type
){
	g_return_if_fail(LF_IS_ENEMY_AI(self));

	self->spawn_type = type <= 6 ? type : 0;
}

guint
lf_enemy_ai_get_spawn_distance_type(LfEnemyAi *self)
{
	g_return_val_if_fail(LF_IS_ENEMY_AI(self), 0);

	return self->spawn_type;
}

void
lf_enemy_ai_set_water_level(
	LfEnemyAi *self,
	gfloat     level
){
	g_return_if_fail(LF_IS_ENEMY_AI(self));

	self->water_level = isfinite(level) ? level : LF_ENEMY_AI_NO_WATER;
	self->water_probed = TRUE;
}

gfloat
lf_enemy_ai_get_water_level(LfEnemyAi *self)
{
	g_return_val_if_fail(LF_IS_ENEMY_AI(self), LF_ENEMY_AI_NO_WATER);

	return self->water_level;
}

guint
lf_enemy_ai_get_path_length(LfEnemyAi *self)
{
	guint count;

	g_return_val_if_fail(LF_IS_ENEMY_AI(self), 0);

	count = self->path->len / 3;
	return self->following_path && self->path_index < count ? count - self->path_index : 0;
}

gboolean
lf_enemy_ai_get_waypoint(
	LfEnemyAi *self,
	guint      index,
	gfloat    *out
){
	g_return_val_if_fail(LF_IS_ENEMY_AI(self), FALSE);
	g_return_val_if_fail(out != NULL, FALSE);

	if (index >= lf_enemy_ai_get_path_length(self))
		return FALSE;
	memcpy(out, &g_array_index(self->path, gfloat, (self->path_index + index) * 3),
	       sizeof(gfloat) * 3);
	return TRUE;
}

guint
lf_enemy_ai_get_paths_found(LfEnemyAi *self)
{
	g_return_val_if_fail(LF_IS_ENEMY_AI(self), 0);

	return self->paths_found;
}

gboolean
lf_enemy_ai_is_dormant(LfEnemyAi *self)
{
	g_return_val_if_fail(LF_IS_ENEMY_AI(self), FALSE);

	return self->dormant;
}

guint
lf_enemy_ai_get_arrow_count(LfEnemyAi *self)
{
	g_return_val_if_fail(LF_IS_ENEMY_AI(self), 0);

	return self->arrows->len;
}

gboolean
lf_enemy_ai_get_arrow_position(
	LfEnemyAi *self,
	guint      index,
	gfloat    *out
){
	g_return_val_if_fail(LF_IS_ENEMY_AI(self), FALSE);
	g_return_val_if_fail(out != NULL, FALSE);

	if (index >= self->arrows->len)
		return FALSE;
	memcpy(out, g_array_index(self->arrows, Arrow, index).position, sizeof(gfloat) * 3);
	return TRUE;
}

gboolean
lf_enemy_ai_is_bashing(LfEnemyAi *self)
{
	g_return_val_if_fail(LF_IS_ENEMY_AI(self), FALSE);

	return self->bashing;
}

/* ------------------------------------------------------------------ */
/* M12 (U12.2): tactics and telegraphs                                  */

LfEnemyTactics *
lf_enemy_ai_get_tactics_private(LfEnemyAi *self)
{
	return &self->tactics;
}

/* the order of "no tactics": the classic motor, strikes and shots allowed */
static void
clear_order(LfEnemyAi *self)
{
	memset(&self->order, 0, sizeof(self->order));
	self->order.tactic = LF_ENEMY_TACTIC_NONE;
	self->order.may_strike = TRUE;
	self->order.may_shoot = TRUE;
	self->order.speed_share = 1.0f;
}

/* drops a wind-up (stagger, death, a lost target): no blow follows */
static void
cancel_windup(LfEnemyAi *self)
{
	self->windup = 0.0f;
	if (self->enemy != NULL && lf_enemy_get_billboard(self->enemy) != NULL)
		lf_mobile_billboard_set_tell(lf_enemy_get_billboard(self->enemy), 0.0f);
}

/*
 * tell_strength:
 * The tell over a wind-up (after Daggerfall Online's glint): a flare as
 * it begins falling to a steady rim, rising to full in the last
 * LF_ENEMY_AI_TELL_NOW seconds before the swing.
 */
static gfloat
tell_strength(LfEnemyAi *self)
{
	gfloat progress;

	if (self->windup <= 0.0f || self->windup_length <= 0.0f)
		return 0.0f;
	if (self->windup <= LF_ENEMY_AI_TELL_NOW)
		return 1.0f;
	progress = 1.0f - self->windup / self->windup_length;
	if (progress < 0.15f)
		return 0.9f - (progress / 0.15f) * 0.6f;
	return 0.3f + 0.2f * progress;
}

/*
 * start_windup:
 * combat.telegraphs: instead of swinging at once, the foe winds up for
 * LF_ENEMY_AI_WINDUP_MIN .. MAX seconds with its tell and a sound (its
 * attack sound, a swing for the silent humanoids), rooted and turning
 * after its target only through the first half; the swing starts when
 * the wind-up runs out (release_windup()).
 */
static void
start_windup(
	LfEnemyAi       *self,
	LfEntityManager *manager,
	guint            variant
){
	const LfMobileEnemy *definition;
	gfloat feet[3];

	definition = lf_enemy_get_definition(self->enemy);
	self->windup_length = lf_random_float_range(lf_entity_manager_get_random(manager),
	                                            LF_ENEMY_AI_WINDUP_MIN, LF_ENEMY_AI_WINDUP_MAX);
	self->windup = self->windup_length;
	self->windup_variant = variant;

	/* --- G9 (combat.enemy-techniques): a foe with a weapon sometimes puts
	 * its weight behind the blow: the weapon's own technique, with a
	 * longer, plainer tell so it can be seen coming --- */
	self->technique = LF_WEAPON_TECHNIQUE_NONE;
	if (self->opt_enemy_techniques && right_hand(LF_ENTITY(self->enemy)) != NULL &&
	    lf_random_range(lf_entity_manager_get_random(manager), 0, 100) < LF_ENEMY_AI_TECHNIQUE_CHANCE) {
		self->technique = lf_weapon_technique_choose(right_hand(LF_ENTITY(self->enemy)),
		                                             LF_SWING_DIRECTION_NONE, TRUE);
		if (self->technique != LF_WEAPON_TECHNIQUE_NONE) {
			self->windup_length *= LF_ENEMY_AI_TECHNIQUE_WINDUP;
			self->windup = self->windup_length;
		}
	}
	lf_entity_get_position(LF_ENTITY(self->enemy), feet);
	emit_sound(self, manager, "windup", mute_human_sounds(self) ? CLIP_SWING_HIGH : definition->attack_sound,
	           feet, 1.0f);
	g_signal_emit(self, signals[SIGNAL_TELEGRAPH], 0, self->windup_length);
}

/* the wind-up ran out: the swing (its hit frame judges the reach) */
static void
release_windup(
	LfEnemyAi       *self,
	LfEntityManager *manager
){
	LfMobileBillboard *billboard;

	(void)manager;
	billboard = lf_enemy_get_billboard(self->enemy);
	self->windup = 0.0f;
	if (billboard == NULL)
		return;
	lf_mobile_billboard_set_tell(billboard, 0.0f);
	if (lf_mobile_billboard_set_state(billboard, LF_MOBILE_STATE_PRIMARY_ATTACK, self->windup_variant)) {
		set_state(self, LF_ENEMY_AI_STATE_ATTACKING);
		self->struck_pending = TRUE;
	}
}

/* the AI's view of the fight for the tactics layer */
static void
tactics_context(
	LfEnemyAi        *self,
	LfEntityManager  *manager,
	LfTacticsContext *context
){
	const LfMobileEnemy *definition;
	LfEntity *me;

	(void)manager;
	memset(context, 0, sizeof(*context));
	me = LF_ENTITY(self->enemy);
	definition = lf_enemy_get_definition(self->enemy);
	context->me = me;
	context->target = self->target;
	lf_entity_get_position(me, context->feet);
	if (self->target != NULL) {
		lf_entity_get_position(self->target, context->target_feet);
		context->target_yaw = lf_entity_get_yaw(self->target);
		context->distance = lf_entity_distance_xz(context->feet, context->target_feet);
	}
	context->reach = LF_ENEMY_AI_MELEE_RANGE;
	context->in_sight = self->in_sight && self->detected && !self->blocked;
	context->shooter = definition->has_ranged_combat ||
	                   (definition->prefers_ranged && definition->casts_spells &&
	                    lf_entity_get_magicka(me) > 0);
	context->struck = self->struck_pending;
	context->attacking = lf_mobile_billboard_is_playing_one_shot(lf_enemy_get_billboard(self->enemy)) &&
	                     lf_mobile_billboard_get_state(lf_enemy_get_billboard(self->enemy)) ==
	                     LF_MOBILE_STATE_PRIMARY_ATTACK;
	context->shot = self->shot_pending;
	context->health = lf_entity_get_health(me);
	context->max_health = lf_entity_get_max_health(me);
	self->struck_pending = FALSE;
	self->shot_pending = FALSE;
}

/*
 * tactic_steer:
 * The flat unit direction from @feet towards @point in @out_direction;
 * returns the flat distance.
 */
static gfloat
tactic_steer(
	const gfloat *feet,
	const gfloat *point,
	gfloat       *out_direction
){
	gfloat distance;

	out_direction[0] = point[0] - feet[0];
	out_direction[1] = 0.0f;
	out_direction[2] = point[2] - feet[2];
	distance = sqrtf(out_direction[0] * out_direction[0] + out_direction[2] * out_direction[2]);
	if (distance > 1e-3f) {
		out_direction[0] /= distance;
		out_direction[2] /= distance;
	}
	return distance;
}

/*
 * tactic_move:
 * Walks towards an order's goal facing the target (or, walking away, the
 * way it goes: it turns first), at a share of its speed.  When the
 * straight walk is blocked (an obstacle or a drop ahead) the way goes
 * through the space's navigator (U12.1: the walk grid or the navigation
 * mesh, as ai.navigation says; the M12 integration), one waypoint at a
 * time, within the manager's path budget; only when there is no
 * navigator or it has no way does it pick another slot instead.
 */
static void
tactic_move(
	LfEnemyAi       *self,
	LfEntityManager *manager,
	gfloat           speed,
	gfloat           delta
){
	LfEntity *entity;
	gfloat feet[3];
	gfloat direction[3];
	gfloat motion[3];
	gfloat steer[3];
	gfloat waypoint[3];
	gfloat distance;
	gfloat moved;
	gboolean airborne;
	gboolean pathing;
	guint i;

	entity = LF_ENTITY(self->enemy);
	lf_entity_get_position(entity, feet);
	airborne = flies(self) || levitating(self) || swims(self);
	memcpy(steer, self->order.goal, sizeof(steer));
	distance = tactic_steer(feet, steer, direction);
	if (distance < 0.25f) {
		if (self->order.face_target && self->has_last_known)
			turn_towards(self, lf_entity_yaw_towards(feet, self->last_known));
		return;
	}

	/*
	 * --- the way: straight when nothing is in the way, else the
	 * navigator's next waypoint (a pillar, a corner, a doorway between
	 * the foe and its slot); a path of an earlier blocked walk is kept
	 * while it leads on, so the foe does not swing back into the wall ---
	 */
	pathing = FALSE;
	obstacle_check(self, manager, direction);
	fall_check(self, manager, direction);
	/* a path to somewhere else (the pursuit's towards the target, an
	 * old slot's) is no way to this goal */
	if (self->path->len > 0 && lf_entity_distance(self->path_goal, self->order.goal) > PATH_GOAL_MOVED)
		clear_path(self);
	if (self->obstacle || self->fall_detected || self->following_path || self->tactic_stalled) {
		if (follow_path(self, manager, self->order.goal, waypoint)) {
			memcpy(steer, waypoint, sizeof(steer));
			distance = tactic_steer(feet, steer, direction);
			pathing = TRUE;
		}
	}

	/* --- facing --- */
	if (self->order.face_target && self->has_last_known)
		turn_towards(self, lf_entity_yaw_towards(feet, self->last_known));
	else if (distance > 1e-3f)
		turn_towards(self, lf_entity_yaw_towards(feet, steer));
	if (!self->order.face_target && !within_yaw(entity, steer, 45.0f))
		return;

	/*
	 * --- no way: another slot next time.  A navigator's leg is trusted
	 * (the capsule slides along what it grazes, and follow_path()'s
	 * stuck clock blocks a leg the capsule cannot take) ---
	 */
	if (!pathing && (self->obstacle || self->fall_detected)) {
		self->tactics.has_slot = FALSE;
		self->tactics.slot_drift = -self->tactics.slot_drift;
		return;
	}
	if (distance < 1e-3f)
		return;
	for (i = 0; i < 3; i++)
		motion[i] = direction[i] * MIN(speed * self->order.speed_share * delta, distance);
	if (swims(self))
		moved = water_move(self, manager, motion, delta);
	else
		moved = move(self, manager, motion, airborne, delta);
	self->moving = moved > 1e-4f;
	/* a straight walk held up by what the obstacle rays miss (a low
	 * wall, a prop's foot): the navigator plans the next update */
	if (!pathing)
		self->tactic_stalled = moved < 0.2f * MIN(speed * self->order.speed_share * delta, distance);
}

LfEnemyTactic
lf_enemy_ai_get_tactic(LfEnemyAi *self)
{
	g_return_val_if_fail(LF_IS_ENEMY_AI(self), LF_ENEMY_TACTIC_NONE);

	if (self->staggered)
		return LF_ENEMY_TACTIC_STAGGERED;
	return self->tactics.tactic;
}

gboolean
lf_enemy_ai_has_strike_token(LfEnemyAi *self)
{
	g_return_val_if_fail(LF_IS_ENEMY_AI(self), FALSE);

	return self->tactics.token || self->tactics.ranged_token;
}

gboolean
lf_enemy_ai_is_winding_up(LfEnemyAi *self)
{
	g_return_val_if_fail(LF_IS_ENEMY_AI(self), FALSE);

	return self->windup > 0.0f;
}

gfloat
lf_enemy_ai_get_windup_remaining(LfEnemyAi *self)
{
	g_return_val_if_fail(LF_IS_ENEMY_AI(self), 0.0f);

	return MAX(self->windup, 0.0f);
}

gboolean
lf_enemy_ai_is_staggered(LfEnemyAi *self)
{
	g_return_val_if_fail(LF_IS_ENEMY_AI(self), FALSE);

	return self->staggered;
}

gboolean
lf_enemy_ai_get_cover(
	LfEnemyAi *self,
	gfloat    *out_cover,
	gfloat    *out_peek
){
	g_return_val_if_fail(LF_IS_ENEMY_AI(self), FALSE);

	if (!self->tactics.has_cover)
		return FALSE;
	if (out_cover != NULL)
		memcpy(out_cover, self->tactics.cover, sizeof(gfloat) * 3);
	if (out_peek != NULL)
		memcpy(out_peek, self->tactics.peek, sizeof(gfloat) * 3);
	return TRUE;
}

gboolean
lf_enemy_ai_find_cover(
	LfEnemyAi       *self,
	LfEntityManager *manager,
	const gfloat    *threat_eye,
	gfloat          *out_cover,
	gfloat          *out_peek
){
	gfloat feet[3];

	g_return_val_if_fail(LF_IS_ENEMY_AI(self), FALSE);
	g_return_val_if_fail(LF_IS_ENTITY_MANAGER(manager), FALSE);
	g_return_val_if_fail(threat_eye != NULL && out_cover != NULL && out_peek != NULL, FALSE);

	if (self->enemy == NULL)
		return FALSE;
	lf_entity_get_position(LF_ENTITY(self->enemy), feet);
	return lf_enemy_tactics_find_cover(lf_entity_manager_get_collision_world(manager),
	                                   lf_entity_manager_get_config(manager), feet, threat_eye, 1.2f,
	                                   out_cover, out_peek);
}

/* ------------------------------------------------------------------ */
/* The update                                                           */

/*
 * take_action:
 * DFU EnemyMotor.TakeAction: ranged attacks first, then touch spells;
 * approach until within the stop distance (classic: melee range, 1.5 m
 * against other enemies), then on guard (enhanced: strafe, back off
 * when too close, retreat when the odds are bad), or just face the
 * target.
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
	LfMobileState animation;
	gfloat direction[3];
	gfloat feet[3];
	gfloat speed;
	gfloat stop;
	gfloat distance;
	gboolean one_shot;
	guint i;

	entity = LF_ENTITY(self->enemy);
	random = lf_entity_manager_get_random(manager);
	lf_entity_get_position(entity, feet);

	speed = ((gfloat)lf_entity_get_attribute(entity, LF_ATTRIBUTE_SPEED) + WALK_BASE) * GLOBAL_SCALE;
	one_shot = lf_mobile_billboard_is_playing_one_shot(lf_enemy_get_billboard(self->enemy));
	if (one_shot && enhanced)
		speed /= ATTACK_SPEED_DIVISOR;
	if (enhanced)
		stop = STOP_DISTANCE;
	else
		stop = LF_IS_PLAYER(self->target) ? LF_ENEMY_AI_MELEE_RANGE : CLASSIC_MELEE_VS_AI;

	get_destination(self, manager);
	for (i = 0; i < 3; i++)
		direction[i] = self->destination[i] - feet[i];
	normalise(direction);
	if (self->avoid_timer <= 0.0f && self->in_sight)
		distance = self->distance;
	else
		distance = lf_entity_distance(self->destination, feet);

	/* the seducer does not act while transforming (OneShotPauseActionsWhilePlaying) */
	animation = lf_mobile_billboard_get_state(lf_enemy_get_billboard(self->enemy));
	if (animation == LF_MOBILE_STATE_SEDUCER_TRANSFORM1 ||
	    animation == LF_MOBILE_STATE_SEDUCER_TRANSFORM2)
		return;

	/*
	 * M12 (combat.telegraphs): a foe winding up or swinging is rooted;
	 * it turns after its target only through the first half of the
	 * wind-up, so a step aside dodges
	 */
	if (self->opt_telegraphs && (self->windup > 0.0f ||
	                             (one_shot && animation == LF_MOBILE_STATE_PRIMARY_ATTACK))) {
		if (self->windup > self->windup_length * 0.5f && self->has_last_known)
			turn_towards(self, lf_entity_yaw_towards(feet, self->last_known));
		return;
	}

	/* --- M12 (ai.tactics): the order of the tactics layer --- */
	if (self->opt_tactics && self->target != NULL) {
		LfTacticsContext context;

		tactics_context(self, manager, &context);
		lf_enemy_tactics_decide(&self->tactics, self, manager, &context, delta, &self->order);
	} else {
		clear_order(self);
	}
	if (self->order.may_shoot &&
	    do_ranged_attack(self, manager, direction, speed, distance, one_shot, enhanced, delta)) {
		if (self->order.has_goal && self->order.tactic == LF_ENEMY_TACTIC_PEEK)
			tactic_move(self, manager, speed, delta);
		return;
	}
	if (self->order.tactic != LF_ENEMY_TACTIC_NONE && self->order.has_goal) {
		tactic_move(self, manager, speed, delta);
		return;
	}
	if (self->order.may_strike && do_touch_spell(self, manager))
		return;
	/* a shooter whose turn has not come stands its ground */
	if (self->order.tactic != LF_ENEMY_TACTIC_NONE && !self->order.may_shoot && !self->order.may_strike) {
		if (!within_yaw(entity, self->destination, ATTACK_YAW_TOLERANCE))
			turn_towards(self, lf_entity_yaw_towards(feet, self->destination));
		return;
	}

	if (self->move_in_timer <= 0.0f && self->avoid_timer <= 0.0f)
		evaluate_move_in(self, random, enhanced);

	if (self->avoid_timer > 0.0f) {
		attempt_move(self, manager, direction, speed, FALSE, FALSE, 0.0f, enhanced, delta);
	} else if (self->following_path ||
	           (!self->retreating && distance >= stop * 2.75f) ||
	           (distance > stop && self->move_in_for_attack)) {
		if (self->change_state_timer <= 0.0f || self->pursuing || self->following_path)
			attempt_move(self, manager, direction, speed, FALSE, FALSE, 0.0f, enhanced, delta);
		else if (!within_yaw(entity, self->destination, ATTACK_YAW_TOLERANCE))
			turn_towards(self, lf_entity_yaw_towards(feet, self->destination));
	} else if (enhanced && self->strafe_timer <= 0.0f) {
		strafe_decision(self, random);
	} else if (self->do_strafe && self->strafe_timer > 0.0f && distance >= stop * 0.8f) {
		attempt_move(self, manager, direction, speed / 4.0f, FALSE, TRUE, distance, enhanced, delta);
	} else if (enhanced && self->in_sight &&
	           (distance < stop * 0.8f ||
	            (!self->move_in_for_attack && distance < stop * self->retreat_multiplier &&
	             (self->change_state_timer <= 0.0f || self->retreating)))) {
		if (self->change_state_timer <= 0.0f || self->retreating)
			attempt_move(self, manager, direction, speed / 2.0f, TRUE, FALSE, 0.0f, enhanced, delta);
	} else if (!within_yaw(entity, self->destination, ATTACK_YAW_TOLERANCE)) {
		turn_towards(self, lf_entity_yaw_towards(feet, self->destination));
	} else {
		set_change_state_timer(self, random, enhanced);
		self->pursuing = FALSE;
		self->retreating = FALSE;
	}
}

/*
 * commanded_walk:
 * M17 (U17.2): the brain's destination, walked like a pursuit: straight
 * when the way is clear, along the walk grid otherwise (follow_path()),
 * with attempt_move()'s turning, obstacle checks and detours.  Within
 * the tolerance the enemy only stands (and keeps its ground contact).
 */
static void
commanded_walk(
	LfEnemyAi       *self,
	LfEntityManager *manager,
	gfloat           delta,
	gboolean         enhanced
){
	LfEntity *entity;
	gfloat feet[3];
	gfloat waypoint[3];
	gfloat direction[3];
	gfloat speed;
	guint i;

	entity = LF_ENTITY(self->enemy);
	lf_entity_get_position(entity, feet);
	if (lf_entity_distance_xz(feet, self->command_point) <= self->command_tolerance) {
		self->following_path = FALSE;
		return;
	}
	speed = ((gfloat)lf_entity_get_attribute(entity, LF_ATTRIBUTE_SPEED) + WALK_BASE) * GLOBAL_SCALE;
	if (self->command_run)
		speed *= COMMAND_RUN_SCALE;
	if (self->avoid_timer > 0.0f) {
		memcpy(self->destination, self->detour_destination, sizeof(gfloat) * 3);
	} else if (clear_path_to(self, manager, self->command_point,
	                         lf_entity_distance(self->command_point, feet))) {
		memcpy(self->destination, self->command_point, sizeof(gfloat) * 3);
		self->following_path = FALSE;
	} else if (follow_path(self, manager, self->command_point, waypoint)) {
		memcpy(self->destination, waypoint, sizeof(gfloat) * 3);
	} else {
		memcpy(self->destination, self->command_point, sizeof(gfloat) * 3);
	}
	self->has_destination = TRUE;
	for (i = 0; i < 3; i++)
		direction[i] = self->destination[i] - feet[i];
	normalise(direction);
	attempt_move(self, manager, direction, speed, FALSE, FALSE, 0.0f, enhanced, delta);
}

/*
 * knockback_movement:
 * DFU KnockbackMovement: pushed at most 25 classic units per second
 * (the speed itself is capped at 40), hurt while faster than 5, losing
 * 5 every classic update; a hard push makes the enemy reconsider its
 * tactic.  TRUE while it acts instead of the enemy (and flyers fall).
 */
static gboolean
knockback_movement(
	LfEnemyAi       *self,
	LfEntityManager *manager,
	gboolean         enhanced,
	gfloat           delta
){
	LfMobileBillboard *billboard;
	LfMobileState state;
	gfloat motion[3];
	gfloat speed;
	guint i;

	if (self->knockback_speed <= 0.0f)
		return FALSE;
	billboard = lf_enemy_get_billboard(self->enemy);
	state = lf_mobile_billboard_get_state(billboard);
	if (state == LF_MOBILE_STATE_SEDUCER_TRANSFORM1 || state == LF_MOBILE_STATE_SEDUCER_TRANSFORM2)
		return FALSE;
	self->knockback_speed = MIN(self->knockback_speed, 40.0f / SPEED_RATIO);
	if (self->knockback_speed > 5.0f / SPEED_RATIO && state != LF_MOBILE_STATE_PRIMARY_ATTACK &&
	    state != LF_MOBILE_STATE_HURT)
		lf_mobile_billboard_set_state(billboard, LF_MOBILE_STATE_HURT, 0);
	speed = MIN(self->knockback_speed, 25.0f / SPEED_RATIO);
	for (i = 0; i < 3; i++)
		motion[i] = self->knockback_direction[i] * speed * delta;
	if (swims(self))
		water_move(self, manager, motion, delta);
	else if (flies(self) || levitating(self))
		move(self, manager, motion, TRUE, delta);
	else {
		motion[1] = 0.0f;
		move(self, manager, motion, FALSE, delta);
	}
	self->moving = TRUE;
	if (self->classic_tick) {
		self->knockback_speed -= 5.0f / SPEED_RATIO;
		if (self->knockback_speed <= 5.0f / SPEED_RATIO)
			self->knockback_speed = 0.0f;
	}
	if (self->knockback_speed > 10.0f / SPEED_RATIO)
		evaluate_move_in(self, lf_entity_manager_get_random(manager), enhanced);
	self->flyer_falls = TRUE;
	return TRUE;
}

/*
 * apply_fall_damage:
 * DFU ApplyFallDamage: landing more than 5 m below the last ground (or
 * a flyer's last controlled height) costs 5 health per metre beyond,
 * bleeds at the centre and sounds.
 */
static void
apply_fall_damage(
	LfEnemyAi       *self,
	LfEntityManager *manager
){
	LfEntity *entity;
	gfloat feet[3];

	entity = LF_ENTITY(self->enemy);
	lf_entity_get_position(entity, feet);
	if (!self->has_grounded_y) {
		self->last_grounded_y = feet[1];
		self->has_grounded_y = TRUE;
	}
	/* in the air without flying: falling (DFU Falls) */
	if (!self->grounded &&
	    ((!flies(self) && !swims(self) && !levitating(self)) || self->flyer_falls))
		self->falls = TRUE;
	if (self->grounded) {
		if (self->falls) {
			gfloat fall;

			fall = self->last_grounded_y - feet[1];
			if (fall > FALL_THRESHOLD) {
				gfloat centre[3];

				lf_entity_damage(entity, (gint)(FALL_HP_PER_M * (fall - FALL_THRESHOLD)),
				                 LF_DAMAGE_SOURCE_FALL, NULL);
				entity_centre(entity, centre);
				show_blood(self, self->enemy, centre);
				emit_sound(self, manager, "fall-damage", CLIP_FALL_DAMAGE, feet, 1.0f);
			}
		}
		self->last_grounded_y = feet[1];
		self->falls = FALSE;
	} else if ((flies(self) && !self->flyer_falls) || levitating(self) ||
	           has_flag(entity, LF_ENTITY_EFFECT_FLAGS_SLOW_FALLING)) {
		self->last_grounded_y = feet[1];
	}
}

/*
 * open_doors:
 * DFU OpenDoors: an enemy that can open doors opens the last known
 * door within 2 m when it is closed and unlocked; with enhanced AI it
 * bashes a locked one in melee reach while it cannot see its target
 * and wants to attack.
 */
static void
open_doors(
	LfEnemyAi       *self,
	LfEntityManager *manager,
	gboolean         enhanced
){
	LfActionSystem *actions;
	LfSceneObject *door;
	gboolean locked;

	self->bashing = FALSE;
	if (!lf_enemy_get_definition(self->enemy)->can_open_doors ||
	    self->door == LF_SCENE_OBJECT_LOAD_ID_NONE)
		return;
	door = find_door(self, manager, self->door);
	actions = get_actions(self, manager);
	if (door == NULL || actions == NULL)
		return;
	locked = lf_action_system_get_door_lock(actions, door) > 0;
	if (self->door_distance < LF_ENEMY_AI_OPEN_DOOR_DISTANCE &&
	    !lf_action_system_is_open(actions, door) && !locked) {
		if (lf_action_system_toggle_door(actions, door, NULL))
			g_signal_emit(self, signals[SIGNAL_DOOR_OPENED], 0, self->door);
		self->door = LF_SCENE_OBJECT_LOAD_ID_NONE;
		return;
	}
	self->bashing = enhanced && !self->in_sight && self->move_in_for_attack &&
	                self->door_distance <= LF_ENEMY_AI_MELEE_RANGE && locked;
}

/*
 * melee_animation:
 * DFU EnemyAttack.FixedUpdate + MeleeAnimation: at classic rate, with
 * the melee timer run out, the Speed roll, the target in sight, in
 * front and within melee range (1.5 m against enemies with classic AI)
 * plus its rate of approach starts the primary attack animation and
 * (one time in two, never for humanoids but the watch) its sound.
 */
static void
melee_animation(
	LfEnemyAi       *self,
	LfEntityManager *manager,
	gboolean         enhanced
){
	const LfMobileEnemy *definition;
	LfMobileBillboard *billboard;
	LfRandom *random;
	gfloat feet[3];
	gfloat reach;
	gint speed;

	if (!self->classic_tick || self->target == NULL || !self->has_last_known ||
	    self->melee_timer > 0.0f || self->bashing || self->windup > 0.0f)
		return;
	/* M12 (ai.tactics): only a foe whose turn it is strikes */
	if (self->opt_tactics && !self->order.may_strike)
		return;
	billboard = lf_enemy_get_billboard(self->enemy);
	if (lf_mobile_billboard_is_playing_one_shot(billboard))
		return;
	random = lf_entity_manager_get_random(manager);
	speed = MAX(lf_entity_get_attribute(LF_ENTITY(self->enemy), LF_ATTRIBUTE_SPEED), SPEED_FLOOR);
	if (lf_random_range(random, 0, speed) < (speed >> 3) + 6)
		return;
	if (!self->in_sight || self->blocked ||
	    !within_yaw(LF_ENTITY(self->enemy), self->last_known, ATTACK_YAW_TOLERANCE))
		return;
	reach = (!enhanced && !LF_IS_PLAYER(self->target)) ? CLASSIC_MELEE_VS_AI : LF_ENEMY_AI_MELEE_RANGE;
	if (self->distance > reach + self->rate_of_approach)
		return;

	definition = lf_enemy_get_definition(self->enemy);
	/* M12 (combat.telegraphs): the blow is wound up first */
	if (self->opt_telegraphs) {
		start_windup(self, manager, pick_attack_variant(definition, random));
		reset_melee_timer(self, manager);
		return;
	}
	if (!lf_mobile_billboard_set_state(billboard, LF_MOBILE_STATE_PRIMARY_ATTACK,
	                                   pick_attack_variant(definition, random)))
		return;
	self->struck_pending = TRUE;
	set_state(self, LF_ENEMY_AI_STATE_ATTACKING);
	lf_entity_get_position(LF_ENTITY(self->enemy), feet);
	if (!mute_human_sounds(self) && lf_random_double(random) > 0.5)
		emit_sound(self, manager, "attack", definition->attack_sound, feet, 1.0f);
	reset_melee_timer(self, manager);
}

/*
 * bash_animation:
 * DFU HandleBashing: a bashing enemy swings at the door on its Speed
 * roll once the melee timer ran out (the hit frame bashes).
 */
static void
bash_animation(
	LfEnemyAi       *self,
	LfEntityManager *manager
){
	LfRandom *random;
	gint speed;

	if (!self->classic_tick || self->melee_timer > 0.0f)
		return;
	random = lf_entity_manager_get_random(manager);
	speed = MAX(lf_entity_get_attribute(LF_ENTITY(self->enemy), LF_ATTRIBUTE_SPEED), SPEED_FLOOR);
	if (lf_random_range(random, 0, speed) < (speed >> 3) + 6)
		return;
	if (lf_mobile_billboard_set_state(lf_enemy_get_billboard(self->enemy),
	                                  LF_MOBILE_STATE_PRIMARY_ATTACK, 0))
		reset_melee_timer(self, manager);
}

/*
 * attract_sounds:
 * DFU EnemySounds: with the player within 16 m, every 3 .. 9 s a move
 * sound (one time in five) or a bark, at a quarter volume when static
 * geometry or a door is between them.  Humanoids but the watch are
 * silent.
 */
static void
attract_sounds(
	LfEnemyAi       *self,
	LfEntityManager *manager,
	gfloat           delta
){
	const LfMobileEnemy *definition;
	LfCollisionWorld *collision;
	LfRandom *random;
	LfPlayer *player;
	gfloat feet[3];
	gfloat player_feet[3];
	gfloat volume;

	player = lf_entity_manager_get_player(manager);
	random = lf_entity_manager_get_random(manager);
	if (self->attract_wait <= 0.0f)
		self->attract_wait = (gfloat)lf_random_range(random, ATTRACT_MIN_DELAY, ATTRACT_MAX_DELAY + 1);
	self->attract_counter += delta;
	if (player == NULL || self->attract_counter <= self->attract_wait)
		return;
	lf_entity_get_position(LF_ENTITY(self->enemy), feet);
	lf_entity_get_position(LF_ENTITY(player), player_feet);
	if (lf_entity_distance(feet, player_feet) >= ATTRACT_RADIUS)
		return;
	self->attract_wait = (gfloat)lf_random_range(random, ATTRACT_MIN_DELAY, ATTRACT_MAX_DELAY + 1);
	self->attract_counter = 0.0f;
	if (mute_human_sounds(self))
		return;

	/* --- muffled behind walls and doors --- */
	volume = 1.0f;
	collision = lf_entity_manager_get_collision_world(manager);
	if (collision != NULL) {
		gfloat direction[3];
		gfloat length;
		guint i;

		for (i = 0; i < 3; i++)
			direction[i] = player_feet[i] - feet[i];
		length = sqrtf(direction[0] * direction[0] + direction[1] * direction[1] +
		               direction[2] * direction[2]);
		if (length > 1e-4f) {
			normalise(direction);
			if (lf_collision_world_raycast(collision, feet, direction, length, NULL))
				volume = MUFFLED_VOLUME;
		}
	}
	definition = lf_enemy_get_definition(self->enemy);
	if (lf_random_double(random) > 0.8)
		emit_sound(self, manager, "move", definition->move_sound, feet, volume);
	else
		emit_sound(self, manager, "bark", definition->bark_sound, feet, volume);
}

/*
 * dormant_check:
 * librefall's update budget: an enemy without a target or arrows,
 * standing on the ground, unpushed and farther than
 * LF_ENEMY_AI_DORMANT_DISTANCE from the player (or with no player) only
 * runs every LF_ENEMY_AI_DORMANT_INTERVAL with the gathered time.
 * Returns the delta to run with now, or 0 to skip this update.
 */
static gfloat
dormant_check(
	LfEnemyAi       *self,
	LfEntityManager *manager,
	gfloat           delta
){
	LfPlayer *player;
	gfloat feet[3];
	gfloat player_feet[3];
	gboolean far_away;

	player = lf_entity_manager_get_player(manager);
	lf_entity_get_position(LF_ENTITY(self->enemy), feet);
	far_away = TRUE;
	if (player != NULL) {
		lf_entity_get_position(LF_ENTITY(player), player_feet);
		far_away = lf_entity_distance(feet, player_feet) > LF_ENEMY_AI_DORMANT_DISTANCE;
	}
	self->dormant = far_away && self->target == NULL && !self->has_last_known &&
	                self->arrows->len == 0 && self->knockback_speed <= 0.0f &&
	                (self->grounded || flies(self) || swims(self)) && self->velocity_y == 0.0f;
	if (!self->dormant) {
		delta += self->dormant_delta;
		self->dormant_delta = 0.0f;
		return delta;
	}
	self->dormant_delta += delta;
	if (self->dormant_delta < LF_ENEMY_AI_DORMANT_INTERVAL)
		return 0.0f;
	delta = MIN(self->dormant_delta, 1.0f);
	self->dormant_delta = 0.0f;
	return delta;
}

/*
 * lf_enemy_ai_update:
 * One step in DFU's FixedUpdate order: senses; then (unless paralyzed)
 * knock-back, gravity, the give-up timer, bashing, the action, fall
 * damage and doors; the melee roll; arrows; attract sounds; the AI
 * state; and the billboard's move/idle choice and frames (whose hit
 * frames land attacks and loose arrows).
 */
void
lf_enemy_ai_update(
	LfEnemyAi       *self,
	LfEntityManager *manager,
	gfloat           delta
){
	g_autoptr(LfEnemyAi) hold = NULL;
	LfMobileBillboard *billboard;
	LfEntity *entity;
	PathBudget *budget;
	gfloat before[3];
	gfloat after[3];
	gboolean enhanced;
	gboolean can_act;
	gboolean airborne;
	gboolean gravity_done;

	g_return_if_fail(LF_IS_ENEMY_AI(self));
	g_return_if_fail(LF_IS_ENTITY_MANAGER(manager));

	if (self->enemy == NULL || !isfinite(delta) || delta <= 0.0f)
		return;
	hold = (LfEnemyAi *)g_object_ref(self);
	entity = LF_ENTITY(self->enemy);
	billboard = lf_enemy_get_billboard(self->enemy);
	self->moving = FALSE;

	/*
	 * M23: the option went off while this enemy was still falling.
	 * Finish now. A living enemy at 0 health would otherwise ignore
	 * every later blow (damage applies nothing once health is 0).
	 */
	if (lf_dramatic_death_ready(entity, FALSE))
		lf_dramatic_death_commit(entity);

	/* --- the dead only lie there (their arrows still fly) --- */
	if (lf_entity_is_dead(entity)) {
		if (self->windup > 0.0f)
			cancel_windup(self);
		if (self->tactics.tactic != LF_ENEMY_TACTIC_NONE || self->tactics.token) {
			lf_enemy_tactics_reset(&self->tactics);
			clear_order(self);
		}
		set_state(self, LF_ENEMY_AI_STATE_DEAD);
		g_clear_weak_pointer(&self->target);
		self->has_last_known = FALSE;
		clear_path(self);
		self->climbing = FALSE;
		if (self->arrows->len > 0) {
			g_set_weak_pointer(&self->manager, manager);
			step_arrows(self, manager, delta);
			g_clear_weak_pointer(&self->manager);
		}
		return;
	}

	/* --- the path budget refills with its leader's time --- */
	budget = path_budget(self, manager);
	if (budget->leader == self)
		budget->tokens = MIN(budget->tokens + delta * PATH_BUDGET_RATE, PATH_BUDGET_MAX);

	/* --- far and idle: think less often --- */
	if (!self->initialised) {
		/* stagger the dormant phases by load id */
		self->initialised = TRUE;
		self->dormant_delta = (gfloat)(lf_entity_get_load_id(entity) % 16u) *
		                      (LF_ENEMY_AI_DORMANT_INTERVAL / 16.0f);
		/* M7 contract (perf lane request 4): spread the classic updates
		 * of a space's enemies over the interval instead of running all
		 * of them in the same frame (deterministic: the load id, no
		 * random draw; the first target search still runs at once) */
		self->classic_timer = (gfloat)(lf_entity_get_load_id(entity) % 16u) *
		                      (CLASSIC_INTERVAL / 16.0f);
		self->last_yaw = lf_entity_get_yaw(entity);
	}
	delta = dormant_check(self, manager, delta);
	if (delta <= 0.0f)
		return;

	/* hit frames reach the manager through the update in progress */
	g_set_weak_pointer(&self->manager, manager);
	if (self->attack_handler == 0 && billboard != NULL)
		self->attack_handler = g_signal_connect_object(billboard, "attack-frame",
		                                               G_CALLBACK(on_attack_frame), self,
		                                               (GConnectFlags)0);

	/* --- timers --- */
	self->clock += (gdouble)delta;
	self->classic_timer += delta;
	self->classic_tick = self->classic_timer >= CLASSIC_INTERVAL;
	if (self->classic_tick)
		self->classic_timer = fmodf(self->classic_timer, CLASSIC_INTERVAL);
	self->melee_timer = MAX(self->melee_timer - delta, 0.0f);
	self->change_state_timer = MAX(self->change_state_timer - delta, 0.0f);
	self->move_in_timer = MAX(self->move_in_timer - delta, 0.0f);
	self->strafe_timer = MAX(self->strafe_timer - delta, 0.0f);
	self->avoid_timer = MAX(self->avoid_timer - delta, 0.0f);
	self->clockwise_timer = MAX(self->clockwise_timer - delta, 0.0f);
	self->replan_timer = MAX(self->replan_timer - delta, 0.0f);
	self->path_progress_timer = MAX(self->path_progress_timer - delta, 0.0f);
	enhanced = config_bool(manager, "enhancements-enhanced-combat-ai");
	/* M12 (U12.2): the options of this update; tactics ride the enhanced motor */
	self->opt_tactics = config_bool_default(manager, "ai-tactics", FALSE);
	self->opt_telegraphs = config_bool_default(manager, "combat-telegraphs", FALSE);
	self->opt_poise = config_bool_default(manager, "combat-poise", FALSE);
	self->opt_wear = config_bool_default(manager, "combat-wear", FALSE);
	self->opt_enemy_techniques = config_bool_default(manager, "combat-enemy-techniques", FALSE);
	self->opt_prop_cover = config_bool_default(manager, "ai-prop-cover", FALSE);
	enhanced = enhanced || self->opt_tactics;
	if (!self->opt_tactics && self->order.tactic != LF_ENEMY_TACTIC_NONE) {
		lf_enemy_tactics_reset(&self->tactics);
		clear_order(self);
	}
	if (!self->opt_telegraphs && self->windup > 0.0f)
		cancel_windup(self);
	{
		LfPoise *poise;
		gboolean was;

		/* M12: the poise meter runs; a stagger (a broken meter or a stun
		 * bash) roots the foe in its hurt pose */
		poise = lf_poise_peek(entity);
		if (poise != NULL)
			lf_poise_update(poise, delta);
		was = self->staggered;
		self->staggered = poise != NULL && lf_poise_is_staggered(poise);
		if (self->staggered) {
			if (self->windup > 0.0f)
				cancel_windup(self);
			self->tactics.token = FALSE;
			self->tactics.tactic = LF_ENEMY_TACTIC_STAGGERED;
			self->order.tactic = LF_ENEMY_TACTIC_STAGGERED;
			if (!was && billboard != NULL)
				lf_mobile_billboard_set_state(billboard, LF_MOBILE_STATE_HURT, 0);
		} else if (was) {
			self->tactics.tactic = LF_ENEMY_TACTIC_NONE;
			clear_order(self);
		}
	}
	airborne = flies(self) || swims(self) || levitating(self);
	self->flyer_falls = FALSE;
	/*
	 * M23: flyer_falls does not make a flyer descend (a flying move is
	 * airborne and skips gravity). A dying flyer whose knockback is
	 * already spent falls by a grounded move, after the reset above.
	 */
	if (lf_dramatic_death_is_pending(entity) && flies(self) && !swims(self) &&
	    !levitating(self) && self->knockback_speed <= 0.0f) {
		gfloat still[3] = { 0.0f, 0.0f, 0.0f };

		self->flyer_falls = TRUE;
		move(self, manager, still, FALSE, delta);
	}
	track_player(self, manager, delta);

	/* a detour ends early once its point is reached */
	if (self->avoid_timer > 0.0f) {
		gfloat feet[3];

		lf_entity_get_position(entity, feet);
		if (lf_entity_distance_xz(feet, self->detour_destination) <= 0.3f)
			self->avoid_timer = 0.0f;
	}

	/* --- senses --- */
	if (!has_flag(entity, LF_ENTITY_EFFECT_FLAGS_PARALYZED)) {
		sense(self, manager, delta, enhanced);
		if (self->detected)
			self->give_up = GIVE_UP_TICKS;
		else if (self->classic_tick && self->give_up > 0)
			self->give_up--;
		if (self->target != NULL && self->give_up <= 0 && !self->detected) {
			/* given up: the target is forgotten until found again */
			self->has_last_known = FALSE;
			self->has_predicted = FALSE;
			g_clear_weak_pointer(&self->target);
			clear_path(self);
		}
	}

	/* --- M12: a wind-up runs out into its swing, or dies with its target --- */
	if (self->windup > 0.0f) {
		if (self->target == NULL || !self->has_last_known || lf_entity_is_dead(self->target)) {
			cancel_windup(self);
		} else {
			self->windup -= delta;
			if (self->windup <= 0.0f)
				release_windup(self, manager);
		}
	}

	/* --- M12 (ai.tactics): a foe that finds its target calls its allies --- */
	if (self->opt_tactics && self->target != NULL && self->detected &&
	    self->tactics.alerted_key != (gconstpointer)self->target) {
		self->tactics.alerted_key = self->target;
		lf_enemy_tactics_alert_allies(self, manager, self->target);
	}

	lf_entity_get_position(entity, before);

	/*
	 * --- paralysis (M5): DFU EnemyMotor/EnemyAttack return at once and
	 * freeze the animation; paralyzed flyers fall, swimmers float
	 */
	if (has_flag(entity, LF_ENTITY_EFFECT_FLAGS_PARALYZED)) {
		gfloat still[3] = { 0.0f, 0.0f, 0.0f };

		if (!swims(self) && !levitating(self))
			move(self, manager, still, FALSE, delta);
		if (!self->grounded)
			self->falls = TRUE;
		apply_fall_damage(self, manager);
		if (lf_dramatic_death_ready(entity, self->knockback_speed <= 0.0f &&
		                            self->grounded && self->velocity_y == 0.0f))
			lf_dramatic_death_commit(entity);
		g_clear_weak_pointer(&self->manager);
		return;
	}

	/* --- the motor --- */
	if (self->climbing) {
		/* the gaps unit (G2): on a ladder it only climbs */
		climb_step(self, delta);
		can_act = FALSE;
		gravity_done = TRUE;
	} else {
		can_act = !knockback_movement(self, manager, enhanced, delta);
		gravity_done = !can_act;
	}
	if (!self->climbing && self->knockback_speed <= 0.0f && !airborne) {
		gfloat still[3] = { 0.0f, 0.0f, 0.0f };

		/* gravity: walkers fall until grounded and do not act while falling */
		if (!self->grounded || self->velocity_y != 0.0f) {
			move(self, manager, still, FALSE, delta);
			gravity_done = TRUE;
			if (!self->grounded) {
				self->falls = TRUE;
				can_act = FALSE;
			}
		}
	}
	/* M17: a commanded walk replaces the fight while it lasts */
	if (self->commanded && self->has_command_point) {
		if (can_act && !self->bashing)
			commanded_walk(self, manager, delta, enhanced);
		can_act = FALSE;
	}
	if (self->target == NULL || !self->has_last_known || self->give_up <= 0) {
		set_change_state_timer(self, lf_entity_manager_get_random(manager), enhanced);
		self->search_mult = 0;
		can_act = FALSE;
	}
	if (self->bashing) {
		bash_animation(self, manager);
		can_act = FALSE;
	}
	if (self->staggered)
		can_act = FALSE;
	/* a body that is already dying does not swing or chase */
	if (lf_dramatic_death_is_pending(entity))
		can_act = FALSE;
	if (can_act)
		take_action(self, manager, delta, enhanced);
	if (!self->moving && !airborne && !gravity_done) {
		gfloat still[3] = { 0.0f, 0.0f, 0.0f };

		/* ground contact while standing */
		move(self, manager, still, FALSE, delta);
	}
	apply_fall_damage(self, manager);
	open_doors(self, manager, enhanced);
	lf_entity_get_position(entity, after);

	/* --- the melee roll (DFU EnemyAttack.FixedUpdate) --- */
	{
		LfMobileState animation;

		animation = lf_mobile_billboard_get_state(billboard);
		if (animation != LF_MOBILE_STATE_SEDUCER_TRANSFORM1 &&
		    animation != LF_MOBILE_STATE_SEDUCER_TRANSFORM2 && !self->staggered &&
		    !lf_dramatic_death_is_pending(entity))
			melee_animation(self, manager, enhanced);
	}

	/* --- arrows and attract sounds --- */
	step_arrows(self, manager, delta);
	if (!lf_entity_is_dead(entity))
		attract_sounds(self, manager, delta);

	/* --- what it is doing --- */
	if (lf_entity_is_dead(entity))
		set_state(self, LF_ENEMY_AI_STATE_DEAD);
	else if (self->target == NULL || !self->has_last_known)
		set_state(self, LF_ENEMY_AI_STATE_IDLE);
	else if (lf_mobile_billboard_get_state(billboard) == LF_MOBILE_STATE_PRIMARY_ATTACK ||
	         lf_mobile_billboard_get_state(billboard) == LF_MOBILE_STATE_RANGED_ATTACK1 ||
	         lf_mobile_billboard_get_state(billboard) == LF_MOBILE_STATE_RANGED_ATTACK2)
		set_state(self, LF_ENEMY_AI_STATE_ATTACKING);
	else if (self->retreating && !self->move_in_for_attack)
		set_state(self, LF_ENEMY_AI_STATE_FLEEING);
	else if (!self->detected)
		set_state(self, LF_ENEMY_AI_STATE_SEARCHING);
	else
		set_state(self, LF_ENEMY_AI_STATE_PURSUING);

	/*
	 * --- the sprite (DFU UpdateToIdleOrMoveAnim): moving or turning
	 * plays the move loop, then frames (the hit lands here)
	 */
	if (self->classic_tick) {
		self->rotating = fabsf(lf_entity_angle_delta(self->last_yaw, lf_entity_get_yaw(entity))) > 1e-3f;
		self->last_yaw = lf_entity_get_yaw(entity);
	}
	/* the corpse is set before the sprite steps, so a settled body does not animate */
	if (lf_dramatic_death_ready(entity, self->knockback_speed <= 0.0f &&
	                            self->grounded && self->velocity_y == 0.0f))
		lf_dramatic_death_commit(entity);
	if (billboard != NULL)
		lf_mobile_billboard_set_tell(billboard, tell_strength(self));
	if (billboard != NULL)
		lf_mobile_billboard_update(billboard, delta,
		                           self->moving || self->rotating ||
		                           lf_entity_distance_xz(before, after) > 1e-4f);
	g_clear_weak_pointer(&self->manager);
}

/* --- M17 (U17.2): driven by a bot brain --- */

void
lf_enemy_ai_set_commanded(
	LfEnemyAi *self,
	gboolean   commanded
){
	g_return_if_fail(LF_IS_ENEMY_AI(self));

	self->commanded = commanded;
	if (!commanded)
		self->has_command_point = FALSE;
}

gboolean
lf_enemy_ai_is_commanded(LfEnemyAi *self)
{
	g_return_val_if_fail(LF_IS_ENEMY_AI(self), FALSE);

	return self->commanded;
}

void
lf_enemy_ai_command_move(
	LfEnemyAi    *self,
	const gfloat *point,
	gfloat        tolerance,
	gboolean      run
){
	g_return_if_fail(LF_IS_ENEMY_AI(self));

	if (point == NULL || !isfinite(point[0]) || !isfinite(point[1]) || !isfinite(point[2])) {
		if (self->has_command_point)
			clear_path(self);
		self->has_command_point = FALSE;
		return;
	}
	/* a new far goal plans its path again */
	if (!self->has_command_point || lf_entity_distance(self->command_point, point) > 1.0f)
		clear_path(self);
	memcpy(self->command_point, point, sizeof(gfloat) * 3);
	self->command_tolerance = MAX(tolerance, 0.1f);
	self->command_run = run;
	self->has_command_point = TRUE;
}

gboolean
lf_enemy_ai_get_command_point(
	LfEnemyAi *self,
	gfloat    *out_point
){
	g_return_val_if_fail(LF_IS_ENEMY_AI(self), FALSE);

	if (!self->has_command_point)
		return FALSE;
	if (out_point != NULL)
		memcpy(out_point, self->command_point, sizeof(gfloat) * 3);
	return TRUE;
}

void
lf_enemy_ai_set_aim_error(
	LfEnemyAi *self,
	gfloat     degrees
){
	g_return_if_fail(LF_IS_ENEMY_AI(self));

	self->aim_error = isfinite(degrees) ? CLAMP(degrees, 0.0f, 90.0f) : 0.0f;
}

gfloat
lf_enemy_ai_get_aim_error(LfEnemyAi *self)
{
	g_return_val_if_fail(LF_IS_ENEMY_AI(self), 0.0f);

	return self->aim_error;
}

gboolean
lf_enemy_ai_is_climbing(LfEnemyAi *self)
{
	g_return_val_if_fail(LF_IS_ENEMY_AI(self), FALSE);

	return self->climbing;
}

guint
lf_enemy_ai_get_climb_count(LfEnemyAi *self)
{
	g_return_val_if_fail(LF_IS_ENEMY_AI(self), 0);

	return self->climbs;
}
