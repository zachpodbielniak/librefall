/*
 * lf-melee.c - the player's melee attacks
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * U3.5 (combat).  Ports the simulation half of Daggerfall Unity's
 * WeaponManager and FPSWeapon (Copyright (C) 2009-2023 Daggerfall
 * Workshop, MIT License; see docs/licenses.org):
 *
 * - input: vanilla gestures (a trail of mouse deltas, at most one
 *   second old, swings once its travel passes the threshold; the summed
 *   vector's angle picks the direction), click (each press swings in a
 *   random direction), hold (holding keeps swinging);
 * - the weapon state machine: a strike animation steps one frame every
 *   lf_formulas_melee_weapon_anim_time() seconds (the hand-to-hand left
 *   swing plays DFU's 0 1 2 3 4 2 1 0 sequence), returns to idle after
 *   its last frame, and resolves its hit once, at LF_MELEE_HIT_FRAME;
 * - the hit: the target (lf_melee_find_target(): the entity ray, then
 *   the arc test, never through walls), lf_formulas_calculate_attack(),
 *   lf_entity_damage() (whose transform hook may change the amount),
 *   sounds, a blood splash, the target turns hostile and on the player,
 *   fatigue and skill tallies;
 * - handedness (controls.handedness): which hand's weapon swings and
 *   whether the view mirrors it;
 * - M6 integration: a swing that reaches a walking townsperson
 *   (WeaponManager's MobilePersonNPC hit) kills them or angers a guard,
 *   and the crime system takes it as murder or assault.
 *
 * Time is the sum of the deltas lf_melee_update() received, never the
 * wall clock, so headless runs with --fixed-dt are reproducible.
 */

#include "librefall.h"
#include "items/lf-items-private.h"
#include "entity/lf-entity-private.h"
#include "combat/lf-casting-private.h"
#include "combat/lf-combat-private.h"
#include "physics/lf-physics-private.h"

#include <math.h>
#include <string.h>

#define DEG2RAD(d) ((gfloat)((d) * G_PI / 180.0))

/* DFU FPSWeapon.leftUnarmedAnims: the hand-to-hand left swing */
static const gint left_unarmed_frames[] = { 0, 1, 2, 3, 4, 2, 1, 0 };
#define LEFT_UNARMED_STEPS ((gint)G_N_ELEMENTS(left_unarmed_frames))

/* one point of the vanilla gesture trail (DFU TimestampedMotion) */
typedef struct {
	gfloat time;
	gfloat dx;
	gfloat dy;   /* up positive, as DFU's MouseY */
} GesturePoint;

/* one reusable blood splash of the active scene */
typedef struct {
	guint  flat;        /* index in the scene's flats */
	guint  record;      /* TEXTURE.380 record */
	gfloat lift;        /* centre minus base height of the flat */
	gfloat time_left;   /* seconds still shown, <= 0: free */
} BloodSplash;

struct _LfMelee {
	GObject        parent_instance;

	LfSession     *session;   /* weak: the session owns the melee */

	/* --- input --- */
	gboolean       held;           /* attack is down */
	gboolean       pressed;        /* a press arrived since the last tick */
	gboolean       press_drew;     /* the current press drew the weapon */
	GArray        *gesture;        /* GesturePoint, oldest first */
	gfloat         gesture_x;
	gfloat         gesture_y;
	gfloat         gesture_travel;
	gfloat         screen_size;
	gfloat         clock;          /* seconds of updates */

	/* --- the swing --- */
	LfWeaponState     state;
	LfSwingDirection  direction;
	gint              frame;
	gint              step;          /* steps taken in this swing */
	gfloat            accum;
	gfloat            tick;          /* seconds per frame of this swing */
	gboolean          damage_done;
	gboolean          swing_left;
	LfWeaponType      swing_type;
	LfItem           *swing_weapon;  /* owned during a swing, nullable */
	gboolean          next_left;     /* dual wield alternation */
	gboolean          use_left;      /* M7: switch-hand chose the left */
	gfloat            drawn_time;    /* M7: seconds a bow is held drawn */

	/* --- blood --- */
	LfScene       *blood_scene;    /* weak */
	GArray        *blood;          /* BloodSplash */

	/* --- M7: the player's arrows in flight (PlayerArrow) --- */
	GArray        *arrows;

	/* --- M12 (U12.2): weapon techniques, the player's poise --- */
	gfloat             held_time;     /* seconds attack has been held while idle */
	gboolean           released;      /* attack came up since the last tick */
	gfloat             release_hold;  /* how long it was held before that release */
	gboolean           charge_next;   /* the swing being started is charged */
	LfWeaponTechnique  technique;     /* of the current swing */
	gboolean           was_staggered;

	/* --- tab targeting: the target a swing's hit prefers --- */
	GWeakRef           aim;
};

/*
 * one of the player's arrows in flight (DFU DaggerfallMissile with
 * IsArrow, shot by WeaponManager); the bow is kept for the damage
 * formulas when it lands
 */
typedef struct {
	gfloat   position[3];
	gfloat   direction[3];
	gfloat   age;
	gfloat   tick;       /* the swing's seconds per frame */
	gfloat   drawn;      /* M11 (U11.3): seconds the bow was drawn */
	LfItem  *bow;        /* owned, nullable */
} PlayerArrow;

static void
player_arrow_clear(gpointer data)
{
	g_clear_object(&((PlayerArrow *)data)->bow);
}

G_DEFINE_FINAL_TYPE(LfMelee, lf_melee, G_TYPE_OBJECT)

enum {
	SIGNAL_SWING,
	SIGNAL_HIT,
	SIGNAL_MISS,
	SIGNAL_TECHNIQUE,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

static void
lf_melee_dispose(GObject *object)
{
	LfMelee *self;

	self = LF_MELEE(object);
	g_clear_weak_pointer(&self->session);
	g_clear_weak_pointer(&self->blood_scene);
	g_clear_object(&self->swing_weapon);
	g_weak_ref_set(&self->aim, NULL);
	G_OBJECT_CLASS(lf_melee_parent_class)->dispose(object);
}

static void
lf_melee_finalize(GObject *object)
{
	LfMelee *self;

	self = LF_MELEE(object);
	g_array_unref(self->gesture);
	g_array_unref(self->blood);
	g_array_unref(self->arrows);
	g_weak_ref_clear(&self->aim);
	G_OBJECT_CLASS(lf_melee_parent_class)->finalize(object);
}

static void
lf_melee_class_init(LfMeleeClass *klass)
{
	G_OBJECT_CLASS(klass)->dispose = lf_melee_dispose;
	G_OBJECT_CLASS(klass)->finalize = lf_melee_finalize;

	/**
	 * LfMelee::swing:
	 * @melee: the melee state
	 * @direction: the #LfSwingDirection
	 */
	signals[SIGNAL_SWING] = g_signal_new("swing", G_TYPE_FROM_CLASS(klass),
		G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 1, LF_TYPE_SWING_DIRECTION);

	/**
	 * LfMelee::hit:
	 * @melee: the melee state
	 * @target: the #LfEntity hit
	 * @damage: damage applied
	 */
	signals[SIGNAL_HIT] = g_signal_new("hit", G_TYPE_FROM_CLASS(klass),
		G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 2, LF_TYPE_ENTITY, G_TYPE_INT);

	/**
	 * LfMelee::miss:
	 * @melee: the melee state
	 * @target: (nullable): the #LfEntity missed, %NULL for thin air
	 */
	signals[SIGNAL_MISS] = g_signal_new("miss", G_TYPE_FROM_CLASS(klass),
		G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 1, LF_TYPE_ENTITY);

	/**
	 * LfMelee::technique:
	 * @melee: the melee state
	 * @technique: the #LfWeaponTechnique of the swing that started
	 *
	 * M12 (`combat.techniques`): a charged swing became a technique.
	 */
	signals[SIGNAL_TECHNIQUE] = g_signal_new("technique", G_TYPE_FROM_CLASS(klass),
		G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 1, LF_TYPE_WEAPON_TECHNIQUE);
}

static void
lf_melee_init(LfMelee *self)
{
	self->gesture = g_array_new(FALSE, FALSE, sizeof(GesturePoint));
	self->blood = g_array_new(FALSE, FALSE, sizeof(BloodSplash));
	self->arrows = g_array_new(FALSE, TRUE, sizeof(PlayerArrow));
	g_array_set_clear_func(self->arrows, player_arrow_clear);
	self->state = LF_WEAPON_STATE_IDLE;
	self->direction = LF_SWING_DIRECTION_NONE;
	self->swing_type = LF_WEAPON_TYPE_MELEE;
	self->screen_size = 1.0f;
	g_weak_ref_init(&self->aim, NULL);
}

LfMelee *
lf_melee_new(LfSession *session)
{
	LfMelee *self;

	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	self = (LfMelee *)g_object_new(LF_TYPE_MELEE, NULL);
	g_set_weak_pointer(&self->session, session);
	return self;
}

/* ------------------------------------------------------------------ */
/* pure helpers (lf-combat-private.h)                                   */

/*
 * lf_melee_gesture_direction:
 * WeaponManager.TrackMouseAttack: the angle (0..360, counter-clockwise
 * from right) is cut into 15 degree sections, ceil(angle / 15).
 */
LfSwingDirection
lf_melee_gesture_direction(
	gfloat x,
	gfloat y
){
	gdouble angle;
	gint section;

	angle = atan2((gdouble)y, (gdouble)x) * 180.0 / G_PI;
	if (angle < 0.0)
		angle += 360.0;
	section = (gint)ceil(angle / 15.0);

	if (section <= 1 || section >= 24)
		return LF_SWING_DIRECTION_RIGHT;
	if (section <= 11)
		return LF_SWING_DIRECTION_UP;
	if (section <= 13)
		return LF_SWING_DIRECTION_LEFT;
	if (section <= 17)
		return LF_SWING_DIRECTION_DOWN_LEFT;
	if (section <= 19)
		return LF_SWING_DIRECTION_DOWN;
	return LF_SWING_DIRECTION_DOWN_RIGHT;
}

/* FPSWeapon.OnAttackDirection */
LfWeaponState
lf_melee_state_for_direction(LfSwingDirection direction)
{
	switch (direction) {
	case LF_SWING_DIRECTION_DOWN:
		return LF_WEAPON_STATE_STRIKE_DOWN;
	case LF_SWING_DIRECTION_DOWN_LEFT:
		return LF_WEAPON_STATE_STRIKE_DOWN_LEFT;
	case LF_SWING_DIRECTION_LEFT:
		return LF_WEAPON_STATE_STRIKE_LEFT;
	case LF_SWING_DIRECTION_RIGHT:
		return LF_WEAPON_STATE_STRIKE_RIGHT;
	case LF_SWING_DIRECTION_DOWN_RIGHT:
		return LF_WEAPON_STATE_STRIKE_DOWN_RIGHT;
	case LF_SWING_DIRECTION_UP:
	case LF_SWING_DIRECTION_UP_LEFT:
	case LF_SWING_DIRECTION_UP_RIGHT:
		return LF_WEAPON_STATE_STRIKE_UP;
	case LF_SWING_DIRECTION_NONE:
	default:
		return LF_WEAPON_STATE_IDLE;
	}
}

/*
 * lf_melee_is_back_facing:
 * The billboard faces the viewer by 8 orientations of 45 degrees; the
 * back view (orientation 4) covers headings within 22.5 degrees of
 * "facing away".  The angle between the target's heading and the
 * direction from the target to the attacker is therefore above 157.5.
 */
gboolean
lf_melee_is_back_facing(
	const gfloat *target_position,
	gfloat        target_yaw,
	const gfloat *attacker_position
){
	gfloat to_x;
	gfloat to_z;
	gfloat length;
	gfloat dot;

	g_return_val_if_fail(target_position != NULL, FALSE);
	g_return_val_if_fail(attacker_position != NULL, FALSE);

	to_x = attacker_position[0] - target_position[0];
	to_z = attacker_position[2] - target_position[2];
	length = sqrtf(to_x * to_x + to_z * to_z);
	if (length < 1e-4f || !isfinite(target_yaw))
		return FALSE;

	/* heading (sin yaw, cos yaw), as the camera's forward */
	dot = (sinf(DEG2RAD(target_yaw)) * to_x + cosf(DEG2RAD(target_yaw)) * to_z) / length;
	return dot < cosf(DEG2RAD(157.5f));
}

/*
 * lf_melee_get_anim_time:
 * The rules' number when it is usable, else FormulaHelper's own
 * GetMeleeWeaponAnimTime so a swing always ends.
 */
gfloat
lf_melee_get_anim_time(
	gint         speed,
	LfWeaponType weapon_type,
	gboolean     two_handed
){
	gfloat seconds;

	seconds = lf_formulas_melee_weapon_anim_time(speed, weapon_type, two_handed);
	if (isfinite(seconds) && seconds > 0.0f && seconds < 10.0f)
		return seconds;

	speed = CLAMP(speed, 0, LF_FORMULAS_MAX_STAT_VALUE);
	return 3.0f * (gfloat)(115 - speed) / LF_MELEE_CLASSIC_FRAME_UPDATE;
}

/* DaggerfallUnityItem.GetSwingSound (DFU Weapons template indices) */
gint
lf_melee_swing_sound(gint template_index)
{
	switch (template_index) {
	case 126:   /* warhammer */
	case 127:   /* battle axe */
	case 121:   /* katana */
	case 122:   /* claymore */
	case 123:   /* dai-katana */
	case 125:   /* flail */
		return LF_COMBAT_CLIP_SWING_LOW_PITCH;
	case 118:   /* broadsword */
	case 120:   /* longsword */
	case 119:   /* saber */
	case 117:   /* wakazashi */
	case 128:   /* war axe */
	case 115:   /* staff */
	case 124:   /* mace */
		return LF_COMBAT_CLIP_SWING_MEDIUM_PITCH;
	case 129:   /* short bow */
	case 130:   /* long bow */
		return LF_COMBAT_CLIP_ARROW_SHOOT;
	case 113:   /* dagger */
	case 114:   /* tanto */
	case 116:   /* shortsword */
	default:
		/* hand-to-hand swings high too (WeaponManager.SetMelee) */
		return LF_COMBAT_CLIP_SWING_HIGH_PITCH;
	}
}

/* DaggerfallUnityItem.GetEquipSound, weapons only */
gint
lf_melee_equip_sound(gint template_index)
{
	switch (template_index) {
	case 127:
	case 128:
		return LF_COMBAT_CLIP_EQUIP_AXE;
	case 118:
	case 120:
	case 119:
	case 121:
		return LF_COMBAT_CLIP_EQUIP_LONG_BLADE;
	case 122:
	case 123:
		return LF_COMBAT_CLIP_EQUIP_TWO_HANDED;
	case 113:
	case 114:
	case 117:
	case 116:
		return LF_COMBAT_CLIP_EQUIP_SHORT_BLADE;
	case 125:
		return LF_COMBAT_CLIP_EQUIP_FLAIL;
	case 124:
	case 126:
		return LF_COMBAT_CLIP_EQUIP_MACE_OR_HAMMER;
	case 115:
		return LF_COMBAT_CLIP_EQUIP_STAFF;
	case 129:
	case 130:
		return LF_COMBAT_CLIP_EQUIP_BOW;
	default:
		return LF_SOUND_CLIP_NONE;
	}
}

/* ------------------------------------------------------------------ */
/* target selection                                                     */

/* TRUE when the first solid hit along eye -> point is nearer than @distance */
static gboolean
blocked(
	LfCollisionWorld *collision,
	const gfloat     *eye,
	const gfloat     *direction,
	gfloat            distance
){
	LfCollisionHit hit;

	if (collision == NULL || distance <= 0.0f)
		return FALSE;
	if (!lf_collision_world_raycast_solid(collision, eye, direction, distance, &hit))
		return FALSE;
	return hit.distance < distance;
}

/* DFU MeleeAttackFriendlyProtection: allies and passive enemies are
 * hit only when the ray points straight at them */
static gboolean
protected_target(LfEntity *entity)
{
	if (lf_entity_get_team(entity) == LF_MOBILE_TEAM_PLAYER_ALLY)
		return TRUE;
	return LF_IS_ENEMY(entity) && !lf_enemy_is_hostile(LF_ENEMY(entity));
}

/*
 * arc_target:
 * The nearest living entity within reach whose surface the player
 * faces (horizontal angle within LF_MELEE_ARC_DEGREES) with a clear
 * line from the eye to the nearest point of its cylinder at eye level.
 */
static LfEntity *
arc_target(
	LfEntityManager  *entities,
	LfCollisionWorld *collision,
	LfEntity         *attacker,
	const gfloat     *eye,
	const gfloat     *forward,
	gfloat            reach,
	gfloat           *out_distance,
	gfloat           *out_point
){
	LfEntity *best;
	gfloat best_distance;
	gfloat flat;
	gfloat min_dot;
	guint count;
	guint i;

	best = NULL;
	best_distance = G_MAXFLOAT;
	flat = sqrtf(forward[0] * forward[0] + forward[2] * forward[2]);
	min_dot = cosf(DEG2RAD(LF_MELEE_ARC_DEGREES));
	count = lf_entity_manager_get_count(entities);

	for (i = 0; i < count; i++) {
		LfEntity *entity;
		gfloat feet[3];
		gfloat point[3];
		gfloat dir[3];
		gfloat dx;
		gfloat dz;
		gfloat horizontal;
		gfloat surface;
		gfloat length;

		entity = lf_entity_manager_get_entity(entities, i);
		if (entity == NULL || entity == attacker || lf_entity_is_dead(entity) ||
		    protected_target(entity))
			continue;

		/* within reach of the cylinder's surface */
		lf_entity_get_position(entity, feet);
		dx = feet[0] - eye[0];
		dz = feet[2] - eye[2];
		horizontal = sqrtf(dx * dx + dz * dz);
		surface = MAX(horizontal - LF_ENEMY_AI_RADIUS, 0.0f);
		if (surface > reach)
			continue;
		if (eye[1] < feet[1] - reach || eye[1] > feet[1] + LF_MELEE_TARGET_HEIGHT + reach)
			continue;

		/* in front: a target the player stands inside always counts */
		if (horizontal > LF_ENEMY_AI_RADIUS && flat > 1e-3f &&
		    (dx * forward[0] + dz * forward[2]) / (horizontal * flat) < min_dot)
			continue;

		/* the nearest point of its cylinder at eye height */
		if (horizontal > 1e-4f) {
			point[0] = feet[0] - dx / horizontal * MIN(LF_ENEMY_AI_RADIUS, horizontal);
			point[2] = feet[2] - dz / horizontal * MIN(LF_ENEMY_AI_RADIUS, horizontal);
		} else {
			point[0] = feet[0];
			point[2] = feet[2];
		}
		point[1] = CLAMP(eye[1], feet[1], feet[1] + LF_MELEE_TARGET_HEIGHT);
		dir[0] = point[0] - eye[0];
		dir[1] = point[1] - eye[1];
		dir[2] = point[2] - eye[2];
		length = sqrtf(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]);
		if (length > reach)
			continue;
		if (length > 1e-4f && blocked(collision, eye, dir, length))
			continue;

		if (length < best_distance) {
			best = entity;
			best_distance = length;
			if (out_point != NULL) {
				out_point[0] = point[0];
				out_point[1] = point[1];
				out_point[2] = point[2];
			}
		}
	}
	if (best != NULL && out_distance != NULL)
		*out_distance = best_distance;
	return best;
}

/*
 * aim_target_in_reach:
 * Tab targeting: the target the swing prefers when it is alive, within
 * the swing's reach of the eye (the cylinder's surface), within
 * LF_TARGETING_FACING_DEGREES of the look and not behind a wall.  Only
 * the aim changes: the roll and the damage stay the swing's own.
 */
static gboolean
aim_target_in_reach(
	LfCollisionWorld *collision,
	LfEntity         *target,
	const gfloat     *eye,
	const gfloat     *forward,
	gfloat           *out_distance,
	gfloat           *out_point
){
	gfloat feet[3];
	gfloat point[3];
	gfloat dir[3];
	gfloat dx;
	gfloat dz;
	gfloat horizontal;
	gfloat flat;
	gfloat reach;
	gfloat length;

	if (target == NULL || lf_entity_is_dead(target))
		return FALSE;
	reach = LF_MELEE_REACH + LF_MELEE_SPHERE_RADIUS;
	lf_entity_get_position(target, feet);
	dx = feet[0] - eye[0];
	dz = feet[2] - eye[2];
	horizontal = sqrtf(dx * dx + dz * dz);
	if (MAX(horizontal - LF_ENEMY_AI_RADIUS, 0.0f) > reach)
		return FALSE;
	if (eye[1] < feet[1] - reach || eye[1] > feet[1] + LF_MELEE_TARGET_HEIGHT + reach)
		return FALSE;
	flat = sqrtf(forward[0] * forward[0] + forward[2] * forward[2]);
	if (horizontal > LF_ENEMY_AI_RADIUS && flat > 1e-3f &&
	    (dx * forward[0] + dz * forward[2]) / (horizontal * flat) < cosf(DEG2RAD((gfloat)LF_TARGETING_FACING_DEGREES)))
		return FALSE;
	/* the nearest point of its cylinder at eye height */
	if (horizontal > 1e-4f) {
		point[0] = feet[0] - dx / horizontal * MIN(LF_ENEMY_AI_RADIUS, horizontal);
		point[2] = feet[2] - dz / horizontal * MIN(LF_ENEMY_AI_RADIUS, horizontal);
	} else {
		point[0] = feet[0];
		point[2] = feet[2];
	}
	point[1] = CLAMP(eye[1], feet[1], feet[1] + LF_MELEE_TARGET_HEIGHT);
	dir[0] = point[0] - eye[0];
	dir[1] = point[1] - eye[1];
	dir[2] = point[2] - eye[2];
	length = sqrtf(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]);
	if (length > reach)
		return FALSE;
	if (length > 1e-4f) {
		dir[0] /= length;
		dir[1] /= length;
		dir[2] /= length;
		if (blocked(collision, eye, dir, length))
			return FALSE;
	}
	*out_distance = length;
	memcpy(out_point, point, sizeof(point));
	return TRUE;
}

LfEntity *
lf_melee_find_target(
	LfEntityManager  *entities,
	LfCollisionWorld *collision,
	LfEntity         *attacker,
	const gfloat     *eye,
	const gfloat     *forward,
	gfloat           *out_distance,
	gfloat           *out_point
){
	LfEntity *target;
	gfloat reach;
	gfloat distance;

	g_return_val_if_fail(LF_IS_ENTITY_MANAGER(entities), NULL);
	g_return_val_if_fail(collision == NULL || LF_IS_COLLISION_WORLD(collision), NULL);
	g_return_val_if_fail(eye != NULL && forward != NULL, NULL);

	reach = LF_MELEE_REACH + LF_MELEE_SPHERE_RADIUS;

	/* 1. straight along the look: the entity ray, not through walls */
	distance = 0.0f;
	target = lf_entity_manager_raycast(entities, eye, forward, reach, TRUE, &distance);
	if (target != NULL && target != attacker && !blocked(collision, eye, forward, distance)) {
		if (out_distance != NULL)
			*out_distance = distance;
		if (out_point != NULL) {
			out_point[0] = eye[0] + forward[0] * distance;
			out_point[1] = eye[1] + forward[1] * distance;
			out_point[2] = eye[2] + forward[2] * distance;
		}
		return target;
	}

	/* 2. the swing's arc */
	return arc_target(entities, collision, attacker, eye, forward, reach,
	                  out_distance, out_point);
}

/* ------------------------------------------------------------------ */
/* blood                                                                */

/* forgets the pool when the active scene changed */
static void
blood_follow_scene(
	LfMelee *self,
	LfScene *scene
){
	if (self->blood_scene == scene)
		return;
	g_array_set_size(self->blood, 0);
	g_clear_weak_pointer(&self->blood_scene);
	if (scene != NULL)
		g_set_weak_pointer(&self->blood_scene, scene);
}

gboolean
lf_melee_spawn_blood(
	LfMelee      *self,
	LfWorld      *world,
	gint          blood_index,
	const gfloat *position
){
	g_autoptr(GError) error = NULL;
	BloodSplash splash;
	LfScene *scene;
	gfloat base[3];
	gfloat placed[3];
	guint used;
	guint before;
	guint i;

	g_return_val_if_fail(LF_IS_MELEE(self), FALSE);
	g_return_val_if_fail(LF_IS_WORLD(world), FALSE);
	g_return_val_if_fail(position != NULL, FALSE);

	if (blood_index < 0)
		return FALSE;
	scene = lf_world_get_scene(world);
	blood_follow_scene(self, scene);
	if (scene == NULL)
		return FALSE;

	/* a free splash of the same record is reused */
	used = 0;
	for (i = 0; i < self->blood->len; i++) {
		BloodSplash *old;

		old = &g_array_index(self->blood, BloodSplash, i);
		if (old->record != (guint)blood_index)
			continue;
		if (old->time_left > 0.0f) {
			used++;
			continue;
		}
		base[0] = position[0];
		base[1] = position[1] - old->lift;
		base[2] = position[2];
		lf_scene_set_flat_position(scene, old->flat, base);
		lf_scene_set_flat_visible(scene, old->flat, TRUE);
		old->time_left = (gfloat)LF_COMBAT_BLOOD_FRAMES / LF_COMBAT_BLOOD_FPS;
		return TRUE;
	}
	if (used >= LF_COMBAT_BLOOD_MAX)
		return FALSE;

	/* a new flat, centred on the impact point */
	before = lf_scene_get_flat_count(scene);
	if (!lf_scene_add_flat_centered(scene, LF_COMBAT_BLOOD_ARCHIVE, (guint)blood_index,
	                                position, &error)) {
		g_debug("blood splash TEXTURE.%03d record %d: %s", LF_COMBAT_BLOOD_ARCHIVE,
		        blood_index, error != NULL ? error->message : "not added");
		return FALSE;
	}
	if (lf_scene_get_flat_count(scene) == before)
		return FALSE;   /* a spawn-flat hook vetoed it */

	splash.flat = before;
	splash.record = (guint)blood_index;
	lf_scene_get_flat(scene, before, NULL, NULL, placed);
	splash.lift = position[1] - placed[1];
	splash.time_left = (gfloat)LF_COMBAT_BLOOD_FRAMES / LF_COMBAT_BLOOD_FPS;
	g_array_append_val(self->blood, splash);
	return TRUE;
}

guint
lf_melee_get_blood_active(LfMelee *self)
{
	guint active;
	guint i;

	g_return_val_if_fail(LF_IS_MELEE(self), 0);

	active = 0;
	for (i = 0; i < self->blood->len; i++) {
		if (g_array_index(self->blood, BloodSplash, i).time_left > 0.0f)
			active++;
	}
	return active;
}

/* counts splashes down and hides the finished ones */
static void
update_blood(
	LfMelee *self,
	gfloat   delta
){
	guint i;

	if (self->blood_scene == NULL) {
		g_array_set_size(self->blood, 0);
		return;
	}
	for (i = 0; i < self->blood->len; i++) {
		BloodSplash *splash;

		splash = &g_array_index(self->blood, BloodSplash, i);
		if (splash->time_left <= 0.0f)
			continue;
		splash->time_left -= delta;
		if (splash->time_left <= 0.0f)
			lf_scene_set_flat_visible(self->blood_scene, splash->flat, FALSE);
	}
}

/* ------------------------------------------------------------------ */
/* hands and weapons                                                    */

static LfPlayer *
get_player(LfMelee *self)
{
	if (self->session == NULL)
		return NULL;
	return lf_session_get_player(self->session);
}

/* an item that can swing: a weapon with an animation set */
static LfItem *
usable_weapon(LfItem *item)
{
	if (item == NULL || !lf_item_is_weapon(item) || lf_item_is_shield(item))
		return NULL;
	if (lf_item_get_weapon_type(item) == LF_WEAPON_TYPE_NONE)
		return NULL;
	return item;
}

static LfHandedness
get_handedness(LfMelee *self)
{
	gint handedness;

	if (self->session == NULL)
		return LF_HANDEDNESS_RIGHT;
	g_object_get(lf_session_get_config(self->session), "controls-handedness", &handedness, NULL);
	return (LfHandedness)handedness;
}

/* M7: whether switch-hand picks the attacking hand (see the header) */
static gboolean
switching_applies(
	LfMelee      *self,
	LfHandedness  handedness
){
	gboolean bow_left;

	if (handedness == LF_HANDEDNESS_BY_HAND)
		return TRUE;
	if (self->session == NULL)
		return FALSE;
	g_object_get(lf_session_get_config(self->session), "enhancements-bow-left-hand-with-switching",
	             &bow_left, NULL);
	return bow_left;
}

/* M7: controls.bow-drawback */
static gboolean
bow_drawback(LfMelee *self)
{
	gboolean drawback;

	if (self->session == NULL)
		return FALSE;
	g_object_get(lf_session_get_config(self->session), "controls-bow-drawback", &drawback, NULL);
	return drawback;
}

/*
 * resolve_hand:
 * The weapon the next swing uses and whether the left hand swings
 * (controls.handedness):
 *   right      the right-hand weapon (or fists), drawn right;
 *   left       the same weapon, drawn mirrored in the left hand;
 *   by-hand    the right-hand weapon, else the left-hand one (mirrored);
 *   dual-wield both hands alternate when both hold weapons.
 * A shield in the left hand never swings (WeaponManager.UpdateHands).
 */
static void
resolve_hand(
	LfMelee       *self,
	gboolean       advance,
	LfItem       **out_weapon,
	gboolean      *out_left
){
	LfPlayer *player;
	LfEquipTable *equipment;
	LfItem *right;
	LfItem *left;
	LfHandedness handedness;

	*out_weapon = NULL;
	*out_left = FALSE;
	handedness = get_handedness(self);

	right = NULL;
	left = NULL;
	player = get_player(self);
	equipment = player != NULL ? lf_entity_get_equipment(LF_ENTITY(player)) : NULL;
	if (equipment != NULL) {
		right = usable_weapon(lf_equip_table_get_item(equipment, LF_EQUIP_SLOT_RIGHT_HAND));
		left = usable_weapon(lf_equip_table_get_item(equipment, LF_EQUIP_SLOT_LEFT_HAND));
	}

	/*
	 * M7: the hand switch-hand chose (DFU usingRightHand), with bows in
	 * the left hand or the by-hand rule.  A bow is drawn as it is, not
	 * mirrored; an empty chosen hand fights with the other's weapon.
	 */
	if (switching_applies(self, handedness)) {
		LfItem *chosen;
		LfItem *other;

		chosen = self->use_left ? left : right;
		other = self->use_left ? right : left;
		if (chosen == NULL && handedness == LF_HANDEDNESS_BY_HAND) {
			*out_weapon = other;
			*out_left = other != NULL && other == left;
		} else {
			*out_weapon = chosen;
			*out_left = self->use_left;
		}
		if (*out_weapon != NULL && lf_item_get_weapon_type(*out_weapon) == LF_WEAPON_TYPE_BOW)
			*out_left = FALSE;
		return;
	}

	switch (handedness) {
	case LF_HANDEDNESS_LEFT:
		*out_weapon = right;
		*out_left = TRUE;
		break;
	case LF_HANDEDNESS_BY_HAND:
		*out_weapon = right != NULL ? right : left;
		*out_left = right == NULL && left != NULL;
		break;
	case LF_HANDEDNESS_DUAL_WIELD:
		if (right != NULL && left != NULL) {
			*out_left = self->next_left;
			*out_weapon = self->next_left ? left : right;
			if (advance)
				self->next_left = !self->next_left;
		} else {
			*out_weapon = right != NULL ? right : left;
			*out_left = right == NULL && left != NULL;
		}
		break;
	case LF_HANDEDNESS_RIGHT:
	default:
		*out_weapon = right;
		break;
	}
}

static LfWeaponType
item_weapon_type(LfItem *weapon)
{
	LfWeaponType type;

	if (weapon == NULL)
		return LF_WEAPON_TYPE_MELEE;
	type = lf_item_get_weapon_type(weapon);
	return type == LF_WEAPON_TYPE_NONE ? LF_WEAPON_TYPE_MELEE : type;
}

/* the player's effects, NULL without a player */
static LfEffectManager *
player_effects(LfMelee *self)
{
	LfPlayer *player;

	player = get_player(self);
	return player != NULL ? lf_entity_get_effects(LF_ENTITY(player)) : NULL;
}

/* M7 (special lane request 6): a lycanthrope in beast form fights with
 * its claws whatever the hands hold (DFU LycanthropyEffect.SetFPSWeapon) */
static LfWeaponType
weapon_type_of(
	LfMelee *self,
	LfItem  *weapon
){
	LfEffectManager *effects;

	effects = player_effects(self);
	if (effects != NULL)
		return lf_curses_get_weapon_type(effects, item_weapon_type(weapon));
	return item_weapon_type(weapon);
}

/* ------------------------------------------------------------------ */
/* ready, input                                                         */

gboolean
lf_melee_is_ready(LfMelee *self)
{
	LfPlayer *player;

	g_return_val_if_fail(LF_IS_MELEE(self), FALSE);

	player = get_player(self);
	return player != NULL && lf_player_is_weapon_ready(player);
}

/*
 * lf_melee_toggle_ready:
 * WeaponManager.ToggleSheath: drawing a real weapon plays its equip
 * sound; fists draw silently.  Refused during a swing and when dead.
 */
gboolean
lf_melee_toggle_ready(LfMelee *self)
{
	LfPlayer *player;
	LfItem *weapon;
	gboolean left;
	gboolean ready;

	g_return_val_if_fail(LF_IS_MELEE(self), FALSE);

	player = get_player(self);
	if (player == NULL)
		return FALSE;
	ready = lf_player_is_weapon_ready(player);
	if (self->state != LF_WEAPON_STATE_IDLE || lf_entity_is_dead(LF_ENTITY(player)) ||
	    lf_session_is_player_dead(self->session) || lf_spirit_session_is_ghost(self->session))
		return ready;

	ready = !ready;
	lf_player_set_weapon_ready(player, ready);
	g_array_set_size(self->gesture, 0);
	self->gesture_x = self->gesture_y = self->gesture_travel = 0.0f;

	if (ready) {
		resolve_hand(self, FALSE, &weapon, &left);
		if (weapon != NULL) {
			gint clip;

			clip = lf_melee_equip_sound(lf_item_get_template_index(weapon));
			if (clip == LF_SOUND_CLIP_NONE)
				clip = LF_COMBAT_CLIP_DRAW_WEAPON;
			lf_session_play_sound(self->session, clip, NULL, 1.0f);
		}
	}
	return ready;
}

/*
 * lf_melee_set_attack_held:
 * A press (up -> down edge) is latched for the next tick; a press with
 * the weapon sheathed draws it and is used up (the next press swings).
 */
void
lf_melee_set_attack_held(
	LfMelee  *self,
	gboolean  held
){
	g_return_if_fail(LF_IS_MELEE(self));

	held = held != FALSE;
	if (held && !self->held) {
		if (!lf_melee_is_ready(self) && self->state == LF_WEAPON_STATE_IDLE) {
			lf_melee_toggle_ready(self);
			self->press_drew = TRUE;
		} else {
			self->pressed = TRUE;
		}
	}
	if (!held && self->held) {
		/* M12: a release ends a charge (click mode swings on it) */
		self->released = TRUE;
		self->release_hold = self->held_time;
	}
	if (!held) {
		self->press_drew = FALSE;
		g_array_set_size(self->gesture, 0);
		self->gesture_x = self->gesture_y = self->gesture_travel = 0.0f;
	}
	self->held = held;
}

/* drops trail points older than LF_MELEE_GESTURE_SECONDS (Gesture.TrimOld) */
static void
trim_gesture(LfMelee *self)
{
	guint old;

	old = 0;
	while (old < self->gesture->len) {
		GesturePoint *point;

		point = &g_array_index(self->gesture, GesturePoint, old);
		if (self->clock - point->time <= LF_MELEE_GESTURE_SECONDS)
			break;
		self->gesture_x -= point->dx;
		self->gesture_y -= point->dy;
		self->gesture_travel -= sqrtf(point->dx * point->dx + point->dy * point->dy);
		old++;
	}
	if (old > 0)
		g_array_remove_range(self->gesture, 0, old);
	if (self->gesture->len == 0)
		self->gesture_x = self->gesture_y = self->gesture_travel = 0.0f;
}

void
lf_melee_add_gesture(
	LfMelee *self,
	gfloat   dx,
	gfloat   dy,
	gfloat   screen_size
){
	GesturePoint point;

	g_return_if_fail(LF_IS_MELEE(self));

	if (!isfinite(dx) || !isfinite(dy))
		return;
	if (isfinite(screen_size) && screen_size >= 1.0f)
		self->screen_size = screen_size;
	if (!self->held || self->state != LF_WEAPON_STATE_IDLE)
		return;

	trim_gesture(self);
	point.time = self->clock;
	point.dx = dx;
	point.dy = -dy;   /* the API's y grows down, DFU's MouseY up */
	g_array_append_val(self->gesture, point);
	self->gesture_x += point.dx;
	self->gesture_y += point.dy;
	self->gesture_travel += sqrtf(dx * dx + dy * dy);
}

/* the vanilla gesture's direction once it travelled far enough */
static LfSwingDirection
track_gesture(LfMelee *self)
{
	gdouble sensitivity;
	gfloat threshold;
	LfSwingDirection direction;

	trim_gesture(self);
	if (self->gesture->len == 0)
		return LF_SWING_DIRECTION_NONE;

	sensitivity = 1.0;
	if (self->session != NULL)
		g_object_get(lf_session_get_config(self->session),
		             "controls-weapon-sensitivity", &sensitivity, NULL);
	threshold = LF_MELEE_GESTURE_THRESHOLD / (gfloat)MAX(sensitivity, 0.01);
	if (self->gesture_travel / self->screen_size < threshold)
		return LF_SWING_DIRECTION_NONE;

	direction = lf_melee_gesture_direction(self->gesture_x, self->gesture_y);
	g_array_set_size(self->gesture, 0);
	self->gesture_x = self->gesture_y = self->gesture_travel = 0.0f;
	return direction;
}

/* click and hold swings: Random.Range(UpRight, DownRight + 1) */
static LfSwingDirection
random_direction(LfMelee *self)
{
	LfRandom *random;
	gint value;

	random = self->session != NULL ? lf_session_get_random(self->session) : NULL;
	if (random == NULL)
		return LF_SWING_DIRECTION_DOWN;
	value = lf_random_range(random, (gint)LF_SWING_DIRECTION_UP_RIGHT,
	                        (gint)LF_SWING_DIRECTION_DOWN_RIGHT + 1);
	value = CLAMP(value, (gint)LF_SWING_DIRECTION_UP_RIGHT, (gint)LF_SWING_DIRECTION_DOWN_RIGHT);
	return (LfSwingDirection)value;
}

/* ------------------------------------------------------------------ */
/* swings                                                               */

/* starts the strike animation of @direction with the current hand */
/* the player's first ordinary arrow (WeaponManager: no quest arrows) */
static LfItem *
find_arrow(LfPlayer *player)
{
	LfItemCollection *items;
	guint i;

	items = lf_entity_get_items(LF_ENTITY(player));
	for (i = 0; items != NULL && i < lf_item_collection_get_count(items); i++) {
		LfItem *item;

		item = lf_item_collection_get_item(items, i);
		if (lf_item_get_group(item) == LF_ITEM_GROUP_WEAPONS &&
		    lf_item_get_template_index(item) == LF_ITEM_TEMPLATE_ARROW &&
		    lf_item_get_quest_uid(item) == 0)
			return item;
	}
	return NULL;
}

/* a boolean option, FALSE when the configuration does not have it */
static gboolean
config_flag(
	LfMelee     *self,
	const gchar *name
){
	LfConfig *config;
	gboolean value;

	config = self->session != NULL ? lf_session_get_config(self->session) : NULL;
	if (config == NULL || g_object_class_find_property(G_OBJECT_GET_CLASS(config), name) == NULL)
		return FALSE;
	value = FALSE;
	g_object_get(config, name, &value, NULL);
	return value;
}

static gboolean
start_swing(
	LfMelee          *self,
	LfSwingDirection  direction
){
	LfPlayer *player;
	LfItem *weapon;
	gboolean left;
	LfWeaponState state;

	player = get_player(self);
	if (player == NULL || lf_entity_is_dead(LF_ENTITY(player)) ||
	    lf_session_is_player_dead(self->session) || lf_spirit_session_is_ghost(self->session) ||
	    !lf_player_is_weapon_ready(player) || self->state != LF_WEAPON_STATE_IDLE)
		return FALSE;
	/* M12: a staggered player cannot swing */
	if (lf_poise_entity_is_staggered(LF_ENTITY(player)))
		return FALSE;

	resolve_hand(self, TRUE, &weapon, &left);

	/*
	 * --- M12 (combat.techniques): a charged swing is a technique, paid
	 * for in fatigue up front; a random direction (click and hold modes)
	 * takes the weapon's own technique's
	 */
	self->technique = LF_WEAPON_TECHNIQUE_NONE;
	if (self->charge_next && config_flag(self, "combat-techniques") &&
	    weapon_type_of(self, weapon) != LF_WEAPON_TYPE_BOW) {
		LfWeaponTechnique technique;
		gint cost;

		if (direction == LF_SWING_DIRECTION_NONE &&
		    lf_weapon_technique_get_direction(weapon) != LF_SWING_DIRECTION_NONE)
			direction = lf_weapon_technique_get_direction(weapon);
		technique = lf_weapon_technique_choose(weapon, direction, TRUE);
		cost = lf_weapon_technique_get_fatigue(technique);
		if (technique != LF_WEAPON_TECHNIQUE_NONE &&
		    lf_entity_get_fatigue(LF_ENTITY(player)) < cost + LF_MELEE_SWING_FATIGUE) {
			lf_session_post_message(self->session, "You are too tired.");
		} else if (technique != LF_WEAPON_TECHNIQUE_NONE) {
			lf_entity_set_fatigue(LF_ENTITY(player), lf_entity_get_fatigue(LF_ENTITY(player)) - cost);
			self->technique = technique;
		}
	}
	self->charge_next = FALSE;
	if (direction == LF_SWING_DIRECTION_NONE)
		direction = random_direction(self);

	/* a bow always plays its release (DFU without bow drawback); M7: it
	 * needs an arrow (FPSWeapon: "You have no arrows.") */
	if (weapon_type_of(self, weapon) == LF_WEAPON_TYPE_BOW) {
		if (find_arrow(player) == NULL) {
			lf_session_post_message(self->session, "You have no arrows.");
			return FALSE;
		}
		direction = LF_SWING_DIRECTION_DOWN;
	}
	state = lf_melee_state_for_direction(direction);
	if (state == LF_WEAPON_STATE_IDLE)
		return FALSE;

	g_set_object(&self->swing_weapon, weapon);
	self->swing_left = left;
	self->swing_type = weapon_type_of(self, weapon);
	self->tick = lf_melee_get_anim_time(lf_entity_get_attribute(LF_ENTITY(player), LF_ATTRIBUTE_SPEED),
	                                    self->swing_type,
	                                    weapon != NULL && lf_item_is_two_handed(weapon));
	self->state = state;
	self->direction = direction;
	self->frame = 0;
	self->step = 0;
	self->accum = 0.0f;
	self->damage_done = FALSE;

	g_signal_emit(self, signals[SIGNAL_SWING], 0, direction);
	if (self->technique != LF_WEAPON_TECHNIQUE_NONE) {
		lf_session_post_message(self->session, lf_weapon_technique_get_name(self->technique));
		g_signal_emit(self, signals[SIGNAL_TECHNIQUE], 0, self->technique);
	}
	return TRUE;
}

gboolean
lf_melee_attack(
	LfMelee          *self,
	LfSwingDirection  direction
){
	g_return_val_if_fail(LF_IS_MELEE(self), FALSE);
	return start_swing(self, direction);
}

/* the frame the swing's hit is resolved at */
static gint
hit_frame(LfMelee *self)
{
	return self->swing_type == LF_WEAPON_TYPE_BOW ? LF_MELEE_BOW_HIT_FRAME : LF_MELEE_HIT_FRAME;
}

/* frames of the current strike (WeaponBasics: 5, the bow's release 7) */
static gint
strike_frames(LfMelee *self)
{
	if (self->swing_type == LF_WEAPON_TYPE_BOW)
		return 7;
	return LF_MELEE_STRIKE_FRAMES;
}

/* the swing is over: back to idle */
static void
end_swing(LfMelee *self)
{
	self->state = LF_WEAPON_STATE_IDLE;
	self->direction = LF_SWING_DIRECTION_NONE;
	self->frame = 0;
	self->step = 0;
	self->accum = 0.0f;
	self->drawn_time = 0.0f;
	self->technique = LF_WEAPON_TECHNIQUE_NONE;
	g_clear_object(&self->swing_weapon);
}

/*
 * strike_townsperson:
 * WeaponManager.WeaponDamage on a MobilePersonNPC, shared by swings and
 * arrows: anyone but a guard falls (murder); a guard is assaulted and
 * turns on the player.  The crime system reports and spawns the watch.
 */
static void
strike_townsperson(
	LfMelee *self,
	LfNpc   *npc,
	gint     clip
){
	g_autoptr(LfNpc) hold = NULL;
	LfCrimeSystem *crime;
	gboolean killed;

	hold = (LfNpc *)g_object_ref(npc);
	killed = lf_npc_get_kind(npc) != LF_NPC_KIND_GUARD;
	lf_session_play_sound(self->session, clip, NULL, 1.0f);
	if (killed)
		lf_npc_kill(npc);
	crime = lf_session_get_crime(self->session);
	if (crime != NULL)
		lf_crime_system_person_attacked(crime, self->session, npc, killed);
}

/*
 * hit_townsperson:
 * The walking person (not a static one: Daggerfall Unity's weapons pass
 * through those) the swing reaches before any wall.  Returns TRUE when
 * one was hit; the swing then hits nothing else.
 */
static gboolean
hit_townsperson(
	LfMelee          *self,
	LfCollisionWorld *collision,
	const gfloat     *eye,
	const gfloat     *forward
){
	LfCollisionHit wall;
	LfNpcManager *npcs;
	LfNpc *npc;
	gfloat distance;

	npcs = lf_session_get_npcs(self->session);
	if (npcs == NULL)
		return FALSE;
	npc = lf_npc_manager_pick(npcs, eye, forward, LF_MELEE_REACH, &distance);
	if (npc == NULL || lf_npc_get_kind(npc) == LF_NPC_KIND_STATIC)
		return FALSE;
	if (collision != NULL && lf_collision_world_raycast_solid(collision, eye, forward, LF_MELEE_REACH, &wall) &&
	    wall.distance < distance)
		return FALSE;
	strike_townsperson(self, npc, LF_COMBAT_CLIP_HIT1);
	return TRUE;
}

/*
 * sweep_others:
 * M12 (combat.techniques): an axe's sweep also strikes every other foe
 * within reach and LF_WEAPON_TECHNIQUE_SWEEP_ARC of the look, not behind
 * a wall, each with its own attack roll at the sweep's damage.
 */
static void
sweep_others(
	LfMelee          *self,
	LfPlayer         *player,
	LfEntity         *main_target,
	LfEntityManager  *entities,
	LfCollisionWorld *collision,
	LfRandom         *random,
	const gfloat     *eye,
	gfloat            yaw,
	gboolean          poise
){
	g_autoptr(GPtrArray) victims = NULL;
	gfloat feet[3];
	guint i;

	if (entities == NULL || random == NULL)
		return;
	lf_entity_get_position(LF_ENTITY(player), feet);
	victims = g_ptr_array_new_with_free_func(g_object_unref);
	for (i = 0; i < lf_entity_manager_get_count(entities); i++) {
		LfEntity *other;
		gfloat at[3];
		gfloat centre[3];
		gfloat direction[3];
		gfloat distance;
		gfloat delta;
		guint k;

		other = lf_entity_manager_get_entity(entities, i);
		if (other == main_target || LF_IS_PLAYER(other) || lf_entity_is_dead(other) ||
		    protected_target(other))
			continue;
		lf_entity_get_position(other, at);
		if (lf_entity_distance_xz(feet, at) > LF_MELEE_REACH + LF_ENEMY_AI_RADIUS)
			continue;
		delta = lf_entity_angle_delta(yaw, lf_entity_yaw_towards(feet, at));
		if (fabsf(delta) > LF_WEAPON_TECHNIQUE_SWEEP_ARC)
			continue;
		memcpy(centre, at, sizeof(centre));
		centre[1] += 0.9f;
		for (k = 0; k < 3; k++)
			direction[k] = centre[k] - eye[k];
		distance = sqrtf(direction[0] * direction[0] + direction[1] * direction[1] +
		                 direction[2] * direction[2]);
		if (distance > 1e-3f) {
			for (k = 0; k < 3; k++)
				direction[k] /= distance;
			if (blocked(collision, eye, direction, distance))
				continue;
		}
		g_ptr_array_add(victims, g_object_ref(other));
	}
	for (i = 0; i < victims->len; i++) {
		LfEntity *other;
		LfAttackResult result;
		gint applied;

		other = LF_ENTITY(g_ptr_array_index(victims, i));
		memset(&result, 0, sizeof(result));
		lf_formulas_calculate_attack(LF_ENTITY(player), other, self->swing_weapon, self->direction, FALSE,
		                             self->tick, random, &result);
		if (!result.hit || result.damage <= 0) {
			g_signal_emit(self, signals[SIGNAL_MISS], 0, other);
			continue;
		}
		result.damage = MAX(1, (gint)((gfloat)result.damage *
		                              lf_weapon_technique_get_damage_scale(self->technique) *
		                              (poise ? lf_poise_damage_scale(other) : 1.0f) + 0.5f));
		applied = lf_entity_damage(other, result.damage,
		                           self->swing_weapon != NULL ? LF_DAMAGE_SOURCE_MELEE
		                                                      : LF_DAMAGE_SOURCE_HAND_TO_HAND,
		                           LF_ENTITY(player));
		if (poise && applied > 0 && !lf_entity_is_dead(other))
			lf_poise_apply_blow(other, LF_ENTITY(player), self->swing_weapon, applied, FALSE,
			                    lf_weapon_technique_get_poise_scale(self->technique));
		if (LF_IS_ENEMY(other)) {
			lf_enemy_set_hostile(LF_ENEMY(other), TRUE);
			if (lf_enemy_get_ai(LF_ENEMY(other)) != NULL && !lf_entity_is_dead(other))
				lf_enemy_ai_set_target(lf_enemy_get_ai(LF_ENEMY(other)), LF_ENTITY(player));
		}
		g_signal_emit(self, signals[SIGNAL_HIT], 0, other, applied);
	}
}

static void
resolve_hit(LfMelee *self)
{
	g_autoptr(LfEntity) target = NULL;
	LfPlayer *player;
	LfPlayerMotor *motor;
	LfEntityManager *entities;
	LfCollisionWorld *collision;
	LfRandom *random;
	LfAttackResult result;
	gfloat eye[3];
	gfloat forward[3];
	gfloat point[3];
	gfloat feet[3];
	gfloat target_feet[3];
	gfloat yaw;
	gfloat pitch;
	gfloat distance;
	gboolean back;
	gint applied;
	gint swing_clip;

	player = get_player(self);
	motor = lf_session_get_player_motor(self->session);
	entities = lf_session_get_entities(self->session);
	random = lf_session_get_random(self->session);
	if (player == NULL || motor == NULL)
		return;

	/* every swing tires (DecreaseFatigue(swingWeaponFatigueLoss)) */
	lf_entity_set_fatigue(LF_ENTITY(player),
	                      lf_entity_get_fatigue(LF_ENTITY(player)) - LF_MELEE_SWING_FATIGUE);

	swing_clip = self->swing_weapon != NULL
	             ? lf_melee_swing_sound(lf_item_get_template_index(self->swing_weapon))
	             : LF_COMBAT_CLIP_SWING_HIGH_PITCH;

	/* the look ray from the eye */
	lf_player_motor_get_eye_position(motor, eye);
	lf_session_get_player_look(self->session, &yaw, &pitch);
	forward[0] = sinf(DEG2RAD(yaw)) * cosf(DEG2RAD(pitch));
	forward[1] = sinf(DEG2RAD(pitch));
	forward[2] = cosf(DEG2RAD(yaw)) * cosf(DEG2RAD(pitch));
	collision = lf_player_motor_get_collision_world(motor);

	/* M7: a bow shoots one of the player's arrows (WeaponManager: an
	 * arrow missile flies from the eye along the look; it lands in
	 * step_arrows()) */
	if (self->swing_type == LF_WEAPON_TYPE_BOW) {
		LfItem *arrow;

		lf_session_play_sound(self->session, LF_COMBAT_CLIP_ARROW_SHOOT, NULL, 1.0f);
		arrow = find_arrow(player);
		if (arrow != NULL) {
			PlayerArrow flight;

			if (lf_item_get_stack_count(arrow) > 1)
				lf_item_set_stack_count(arrow, lf_item_get_stack_count(arrow) - 1);
			else
				lf_item_collection_remove(lf_entity_get_items(LF_ENTITY(player)), arrow);
			memset(&flight, 0, sizeof(flight));
			memcpy(flight.position, eye, sizeof(flight.position));
			memcpy(flight.direction, forward, sizeof(flight.direction));
			/* tab targeting: the arrow flies at the target */
			if (lf_targeting_get_for_session(self->session) != NULL)
				(void)lf_targeting_get_aim(lf_targeting_get_for_session(self->session), flight.position,
				                           flight.direction, (gfloat)LF_TARGETING_SHOOT_RANGE);
			/* M14 (U14.7): a VR controller aims the arrow */
			(void)lf_session_get_aim_ray(self->session, flight.position, flight.direction);
			flight.tick = self->tick;
			/* the draw: the frames up to the drawn one, then the hold */
			flight.drawn = self->tick * (gfloat)LF_MELEE_BOW_DRAWN_FRAME + self->drawn_time;
			flight.bow = self->swing_weapon != NULL ? (LfItem *)g_object_ref(self->swing_weapon) : NULL;
			g_array_append_val(self->arrows, flight);
		}
		g_signal_emit(self, signals[SIGNAL_MISS], 0, NULL);
		return;
	}

	if (entities != NULL) {
		g_autoptr(LfEntity) aim = NULL;
		LfEntity *found;

		/* tab targeting: the target first, when the swing can reach it */
		aim = (LfEntity *)g_weak_ref_get(&self->aim);
		found = NULL;
		if (aim != NULL && aim != LF_ENTITY(player) &&
		    aim_target_in_reach(collision, aim, eye, forward, &distance, point))
			found = aim;
		if (found == NULL)
			found = lf_melee_find_target(entities, collision, LF_ENTITY(player), eye, forward,
			                             &distance, point);
		/* M12 (combat.techniques): the lunge reaches further along the look */
		if (found == NULL && self->technique == LF_WEAPON_TECHNIQUE_LUNGE) {
			gfloat reach;
			guint k;

			reach = LF_MELEE_REACH + LF_MELEE_SPHERE_RADIUS +
			        lf_weapon_technique_get_reach_bonus(self->technique);
			found = lf_entity_manager_raycast(entities, eye, forward, reach, TRUE, &distance);
			if (found != NULL && (found == LF_ENTITY(player) || blocked(collision, eye, forward, distance)))
				found = NULL;
			for (k = 0; found != NULL && k < 3; k++)
				point[k] = eye[k] + forward[k] * distance;
		}
		if (found != NULL)
			target = (LfEntity *)g_object_ref(found);
	}

	/* M6 integration: a townsperson in reach (WeaponManager's
	 * MobilePersonNPC hit): an ordinary one dies (murder), a guard
	 * turns on the player (assault: the crime system calls the watch,
	 * which takes the guards among the townsfolk first) */
	if (target == NULL && hit_townsperson(self, collision, eye, forward)) {
		g_signal_emit(self, signals[SIGNAL_MISS], 0, NULL);
		return;
	}

	/* thin air or a wall (WeaponEnvDamage: a thud or a clang) */
	if (target == NULL)
		g_debug("melee: swing found no target (eye %.1f %.1f %.1f, look %.0f/%.0f)", (gdouble)eye[0],
		        (gdouble)eye[1], (gdouble)eye[2], (gdouble)yaw, (gdouble)pitch);
	if (target == NULL) {
		LfCollisionHit hit;

		if (collision != NULL &&
		    lf_collision_world_raycast_solid(collision, eye, forward, LF_MELEE_REACH, &hit))
			lf_session_play_sound(self->session,
			                      self->swing_weapon == NULL ? LF_COMBAT_CLIP_HIT2
			                                                 : LF_COMBAT_CLIP_PARRY6,
			                      hit.position, 1.0f);
		else
			lf_session_play_sound(self->session, swing_clip, NULL, 1.0f);
		g_signal_emit(self, signals[SIGNAL_MISS], 0, NULL);
		return;
	}

	/* the attack roll (FormulaHelper.CalculateAttackDamage) */
	lf_entity_get_position(LF_ENTITY(player), feet);
	lf_entity_get_position(target, target_feet);
	back = lf_melee_is_back_facing(target_feet, lf_entity_get_yaw(target), feet);
	memset(&result, 0, sizeof(result));
	if (random != NULL)
		lf_formulas_calculate_attack(LF_ENTITY(player), target, self->swing_weapon,
		                             self->direction, back, self->tick, random, &result);

	/* M12: a technique's damage, more on a staggered target */
	if (result.hit && result.damage > 0) {
		gfloat scale;

		scale = lf_weapon_technique_get_damage_scale(self->technique);
		if (config_flag(self, "combat-poise"))
			scale *= lf_poise_damage_scale(target);
		result.damage = MAX(1, (gint)((gfloat)result.damage * scale + 0.5f));
	}

	g_debug("melee: swing at %s %.1f m away: %s, %d damage", lf_entity_get_name(target) != NULL ?
	        lf_entity_get_name(target) : "?", (gdouble)distance, result.hit ? "hit" : "miss", result.damage);
	applied = 0;
	if (result.hit && result.damage > 0)
		applied = lf_entity_damage(target, result.damage,
		                           self->swing_weapon != NULL ? LF_DAMAGE_SOURCE_MELEE
		                                                      : LF_DAMAGE_SOURCE_HAND_TO_HAND,
		                           LF_ENTITY(player));

	/* G9 (combat.wear): the blow wears the weapon and the struck armour */
	if (applied > 0 && config_flag(self, "combat-wear")) {
		g_autofree gchar *worn = NULL;

		worn = lf_combat_wear_blow(LF_ENTITY(player), self->swing_weapon, target, applied, result.body_part);
		if (worn != NULL)
			lf_session_post_message(self->session, worn);
	}

	/* sounds and blood (EnemySounds, EnemyBlood) */
	if (applied > 0) {
		gint clip;
		const LfMobileEnemy *definition;

		if (random != NULL)
			clip = LF_COMBAT_CLIP_HIT1 + (self->swing_weapon != NULL
			                              ? lf_random_range(random, 0, 5)
			                              : lf_random_range(random, 2, 4));
		else
			clip = LF_COMBAT_CLIP_HIT1;
		lf_session_play_sound(self->session, clip, point, 1.0f);

		/* M7 (special lane request 6): the vampire's or the beast's voice
		 * with the strike (DFU OnWeaponHitEntity, the custom attack
		 * sounds) */
		if (random != NULL && player_effects(self) != NULL) {
			gint voice;

			voice = lf_curses_roll_attack_sound(player_effects(self),
			                                    lf_entity_get_gender(LF_ENTITY(player)), random);
			if (voice >= 0)
				lf_session_play_sound(self->session, voice, NULL, 1.0f);
		}

		definition = LF_IS_ENEMY(target) ? lf_enemy_get_definition(LF_ENEMY(target)) : NULL;
		lf_melee_spawn_blood(self, lf_session_get_world(self->session),
		                     definition != NULL ? definition->blood_index : 0, point);
	} else {
		const LfMobileEnemy *definition;

		definition = LF_IS_ENEMY(target) ? lf_enemy_get_definition(LF_ENEMY(target)) : NULL;
		if (self->swing_weapon != NULL && definition != NULL && definition->parry_sounds)
			lf_session_play_sound(self->session,
			                      LF_COMBAT_CLIP_PARRY1 +
			                      (random != NULL ? lf_random_range(random, 0, 9) : 0),
			                      point, 1.0f);
		else
			lf_session_play_sound(self->session, swing_clip, NULL, 1.0f);
	}

	/* M7 (enemy AI lane request 6): WeaponManager knocks the enemy back
	 * on every damaging hit and a hurt humanoid cries out one time in
	 * 2.5 */
	if (applied > 0 && LF_IS_ENEMY(target) && lf_enemy_get_ai(LF_ENEMY(target)) != NULL) {
		lf_enemy_ai_apply_hit_knockback(lf_enemy_get_ai(LF_ENEMY(target)), LF_ENTITY(player),
		                                applied, forward);
		if (random != NULL && lf_random_range(random, 1, 101) <= 40)
			lf_enemy_ai_play_pain_voice(lf_enemy_get_ai(LF_ENEMY(target)),
			                            applied >= lf_entity_get_max_health(target) / 4);
	}

	/* M12: poise (combat.poise) and the stun bash's stagger (always) */
	if (applied > 0 && !lf_entity_is_dead(target)) {
		if (config_flag(self, "combat-poise"))
			lf_poise_apply_blow(target, LF_ENTITY(player), self->swing_weapon, applied, FALSE,
			                    lf_weapon_technique_get_poise_scale(self->technique));
		if (self->technique == LF_WEAPON_TECHNIQUE_STUN_BASH)
			lf_poise_stagger(lf_poise_get_for(target), 0.0f);
	}

	/* the target turns on the player (HandleAttackFromSource) */
	if (LF_IS_ENEMY(target)) {
		LfEnemyAi *ai;

		lf_enemy_set_hostile(LF_ENEMY(target), TRUE);
		ai = lf_enemy_get_ai(LF_ENEMY(target));
		if (ai != NULL && !lf_entity_is_dead(target))
			lf_enemy_ai_set_target(ai, LF_ENTITY(player));
	}

	if (result.hit)
		g_signal_emit(self, signals[SIGNAL_HIT], 0, target, applied);
	else
		g_signal_emit(self, signals[SIGNAL_MISS], 0, target);

	/* M12: the sweep takes the others in its arc */
	if (self->technique == LF_WEAPON_TECHNIQUE_SWEEP)
		sweep_others(self, player, target, entities, collision, random, eye, yaw,
		             config_flag(self, "combat-poise"));

	/* skills: the weapon's (or hand-to-hand), critical strike, and
	 * backstabbing for a strike at a turned back */
	if (random != NULL) {
		LfSkill skill;

		skill = LF_SKILL_HAND_TO_HAND;
		if (self->swing_weapon != NULL && self->swing_type != LF_WEAPON_TYPE_WERECREATURE)
			skill = lf_item_template_table_get_skill(lf_item_get_templates(self->swing_weapon),
			                                         lf_item_get_template_index(self->swing_weapon));
		if (skill != LF_SKILL_NONE)
			lf_player_tally_skill(player, skill, 1);
		lf_player_tally_skill(player, LF_SKILL_CRITICAL_STRIKE, 1);
		if (back)
			lf_player_tally_skill(player, LF_SKILL_BACKSTABBING, 1);
	}
}

/*
 * arrow_recovered:
 * M11 (U11.5): whether a landed arrow is recovered: the session's combat
 * feel decides (arrows.recovery, the arrow-landed hook) and sticks a
 * recovered miss in the world; without one, the classic rule (a hit is,
 * a miss is not).
 */
static gboolean
arrow_recovered(
	LfMelee      *self,
	LfEntity     *target,
	const gfloat *point
){
	LfCombatFeel *feel;

	feel = self->session != NULL ? lf_combat_feel_get_for_session(self->session) : NULL;
	if (feel == NULL)
		return target != NULL;
	return lf_combat_feel_land_arrow(feel, target, point);
}

/*
 * arrow_hit:
 * DFU WeaponManager.WeaponDamage for an arrow (arrowHit): the attack
 * formulas with the bow, the hit or parry sound, blood, the knock-back
 * and the pain voice, the arrow into the target's inventory, the target
 * turning on the player, the archery skills.
 */
static void
arrow_hit(
	LfMelee           *self,
	const PlayerArrow *flight,
	LfEntity          *target,
	const gfloat      *point
){
	LfPlayer *player;
	LfRandom *random;
	LfAttackResult result;
	gfloat feet[3];
	gfloat target_feet[3];
	gboolean back;
	gint applied;

	player = get_player(self);
	random = lf_session_get_random(self->session);
	if (player == NULL || lf_entity_is_dead(target))
		return;
	lf_entity_get_position(LF_ENTITY(player), feet);
	lf_entity_get_position(target, target_feet);
	back = lf_melee_is_back_facing(target_feet, lf_entity_get_yaw(target), feet);
	memset(&result, 0, sizeof(result));
	if (random != NULL)
		lf_formulas_calculate_attack(LF_ENTITY(player), target, flight->bow, LF_SWING_DIRECTION_DOWN,
		                             back, flight->drawn, random, &result);
	applied = 0;
	if (result.hit && result.damage > 0)
		applied = lf_entity_damage(target, result.damage, LF_DAMAGE_SOURCE_MELEE, LF_ENTITY(player));
	/* M12 (combat.poise): an arrow's light weight on the poise */
	if (applied > 0 && !lf_entity_is_dead(target) && config_flag(self, "combat-poise"))
		lf_poise_apply_blow(target, LF_ENTITY(player), flight->bow, applied, TRUE, 1.0f);
	lf_session_play_sound(self->session, LF_COMBAT_CLIP_ARROW_HIT, point, 1.0f);
	if (applied > 0) {
		const LfMobileEnemy *definition;

		definition = LF_IS_ENEMY(target) ? lf_enemy_get_definition(LF_ENEMY(target)) : NULL;
		lf_melee_spawn_blood(self, lf_session_get_world(self->session),
		                     definition != NULL ? definition->blood_index : 0, point);
		if (LF_IS_ENEMY(target) && lf_enemy_get_ai(LF_ENEMY(target)) != NULL) {
			lf_enemy_ai_apply_hit_knockback(lf_enemy_get_ai(LF_ENEMY(target)), LF_ENTITY(player),
			                                applied, flight->direction);
			if (random != NULL && lf_random_range(random, 1, 101) <= 40)
				lf_enemy_ai_play_pain_voice(lf_enemy_get_ai(LF_ENEMY(target)),
				                            applied >= lf_entity_get_max_health(target) / 4);
		}
	}
	/* the arrow ends up in the target's inventory (M11, U11.5: when the
	 * combat feel's arrow-landed says it is recovered; classic: always) */
	if (lf_entity_get_items(target) != NULL && lf_session_get_item_templates(self->session) != NULL &&
	    arrow_recovered(self, target, point)) {
		g_autoptr(LfItem) arrow = NULL;

		arrow = lf_item_builder_create_weapon(lf_session_get_item_templates(self->session),
		                                      LF_ITEM_TEMPLATE_ARROW, 0, lf_entity_get_gender(target),
		                                      random, NULL);
		if (arrow != NULL) {
			lf_item_set_stack_count(arrow, 1);
			lf_item_collection_add(lf_entity_get_items(target), arrow);
		}
	}
	if (LF_IS_ENEMY(target)) {
		lf_enemy_set_hostile(LF_ENEMY(target), TRUE);
		if (lf_enemy_get_ai(LF_ENEMY(target)) != NULL && !lf_entity_is_dead(target))
			lf_enemy_ai_set_target(lf_enemy_get_ai(LF_ENEMY(target)), LF_ENTITY(player));
	}
	if (result.hit)
		g_signal_emit(self, signals[SIGNAL_HIT], 0, target, applied);
	else
		g_signal_emit(self, signals[SIGNAL_MISS], 0, target);
	if (random != NULL) {
		lf_player_tally_skill(player, LF_SKILL_ARCHERY, 1);
		lf_player_tally_skill(player, LF_SKILL_CRITICAL_STRIKE, 1);
		if (back)
			lf_player_tally_skill(player, LF_SKILL_BACKSTABBING, 1);
	}
}

/*
 * step_arrows:
 * Flies the player's arrows at the archers' speed: each step sweeps the
 * arrow's sphere against the living entities and casts against the
 * world; the nearest contact ends it.  An arrow flies on with the weapon
 * sheathed and is lost at the end of its lifespan.
 */
static void
step_arrows(
	LfMelee *self,
	gfloat   delta
){
	LfEntityManager *entities;
	LfCollisionWorld *collision;
	LfPlayerMotor *motor;
	guint i;

	if (self->arrows->len == 0 || self->session == NULL)
		return;
	entities = lf_session_get_entities(self->session);
	motor = lf_session_get_player_motor(self->session);
	collision = motor != NULL ? lf_player_motor_get_collision_world(motor) : NULL;
	i = 0;
	while (i < self->arrows->len) {
		PlayerArrow *flight;
		LfCollisionHit wall_hit;
		LfEntity *victim;
		LfNpc *person;
		gfloat person_at;
		gfloat length;
		gfloat wall;
		gfloat nearest;
		guint k;

		flight = &g_array_index(self->arrows, PlayerArrow, i);
		flight->age += delta;
		length = LF_ENEMY_AI_ARROW_SPEED * delta;
		wall = G_MAXFLOAT;
		if (collision != NULL &&
		    lf_collision_world_raycast(collision, flight->position, flight->direction, length, &wall_hit))
			wall = wall_hit.distance;
		/* M12 (ai.prop-cover): a large prop stops the arrow too */
		{
			gfloat prop;

			if (lf_prop_cover_blocks_missile(lf_session_get_config(self->session), collision, flight->position,
			                         flight->direction, MIN(wall, length), &prop) && prop < wall) {
				wall = prop;
				for (k = 0; k < 3; k++)
					wall_hit.position[k] = flight->position[k] + flight->direction[k] * prop;
			}
		}
		nearest = MIN(wall, length);
		victim = NULL;
		for (k = 0; entities != NULL && k < lf_entity_manager_get_count(entities); k++) {
			LfEntity *other;
			gfloat at;

			other = lf_entity_manager_get_entity(entities, k);
			if (LF_IS_PLAYER(other) || lf_entity_is_dead(other))
				continue;
			at = lf_casting_sweep_entity(other, flight->position, flight->direction, 0.15f, nearest);
			if (at >= 0.0f && at <= nearest) {
				nearest = at;
				victim = other;
			}
		}
		/* M7 parity: a walking townsperson in the way takes the arrow
		 * (DaggerfallMissile hands it to WeaponDamage as a swing) */
		person = lf_casting_sweep_townsperson(self->session, flight->position, flight->direction,
		                                      nearest, &person_at);
		if (person != NULL && person_at <= nearest) {
			strike_townsperson(self, person, LF_COMBAT_CLIP_ARROW_HIT);
			g_array_remove_index(self->arrows, i);
			continue;
		}
		if (victim != NULL) {
			g_autoptr(LfEntity) target = (LfEntity *)g_object_ref(victim);
			PlayerArrow landed;
			gfloat point[3];

			for (k = 0; k < 3; k++)
				point[k] = flight->position[k] + flight->direction[k] * nearest;
			landed = *flight;
			landed.bow = landed.bow != NULL ? (LfItem *)g_object_ref(landed.bow) : NULL;
			g_array_remove_index(self->arrows, i);
			arrow_hit(self, &landed, target, point);
			g_clear_object(&landed.bow);
			continue;
		}
		if (wall <= length || flight->age >= LF_ENEMY_AI_ARROW_LIFESPAN) {
			if (wall <= length) {
				gfloat stuck[3];

				lf_session_play_sound(self->session, LF_COMBAT_CLIP_ARROW_HIT, wall_hit.position, 1.0f);
				/* M11 (U11.5): a miss may stick where it struck, a little
				 * back along its flight (arrows.recovery) */
				for (k = 0; k < 3; k++)
					stuck[k] = wall_hit.position[k] - flight->direction[k] * 0.15f;
				arrow_recovered(self, NULL, stuck);
			}
			g_array_remove_index(self->arrows, i);
			continue;
		}
		for (k = 0; k < 3; k++)
			flight->position[k] += flight->direction[k] * length;
		i++;
	}
}

/*
 * advance_frame:
 * One animation step (FPSWeapon.AnimateWeapon).  Returns FALSE when the
 * swing ended.
 */
static gboolean
advance_frame(LfMelee *self)
{
	gboolean left_unarmed;

	left_unarmed = (self->swing_type == LF_WEAPON_TYPE_MELEE ||
	                self->swing_type == LF_WEAPON_TYPE_WERECREATURE) &&
	               self->state == LF_WEAPON_STATE_STRIKE_LEFT;

	if (left_unarmed) {
		self->frame = left_unarmed_frames[self->step];
		self->step++;
		if (self->step >= LEFT_UNARMED_STEPS) {
			end_swing(self);
			return FALSE;
		}
		return TRUE;
	}

	/*
	 * M7: BowDrawback (WeaponManager, FPSWeapon): a bow stays drawn on
	 * frame 3 while attack is held and shoots on release; drawn for
	 * MaxBowHeldDrawnSeconds it is lowered without a shot.
	 */
	if (self->swing_type == LF_WEAPON_TYPE_BOW && self->frame == LF_MELEE_BOW_DRAWN_FRAME &&
	    self->held && bow_drawback(self)) {
		self->drawn_time += self->tick;
		if (self->drawn_time > LF_MELEE_BOW_MAX_DRAWN_SECONDS) {
			end_swing(self);
			return FALSE;
		}
		return TRUE;
	}

	self->step++;
	self->frame++;
	if (self->frame >= strike_frames(self)) {
		end_swing(self);
		return FALSE;
	}
	return TRUE;
}

void
lf_melee_update(
	LfMelee *self,
	gfloat   delta
){
	LfPlayer *player;
	gint mode;
	guint guard;
	gboolean techniques;

	g_return_if_fail(LF_IS_MELEE(self));

	if (!isfinite(delta) || delta < 0.0f)
		delta = 0.0f;
	self->clock += delta;
	update_blood(self, delta);
	step_arrows(self, delta);

	player = get_player(self);
	if (self->session == NULL || player == NULL) {
		self->pressed = FALSE;
		return;
	}

	/* a sheathed or dead player stops mid-swing (WeaponManager hides the
	 * weapon and FPSWeapon resets to idle) */
	if (!lf_player_is_weapon_ready(player) || lf_entity_is_dead(LF_ENTITY(player))) {
		if (self->state != LF_WEAPON_STATE_IDLE)
			end_swing(self);
		self->pressed = FALSE;
		return;
	}

	/* --- M12: the player's poise; a stagger breaks the swing --- */
	{
		LfPoise *poise;
		gboolean staggered;

		poise = lf_poise_peek(LF_ENTITY(player));
		if (poise != NULL)
			lf_poise_update(poise, delta);
		staggered = poise != NULL && lf_poise_is_staggered(poise);
		if (staggered && !self->was_staggered) {
			if (self->state != LF_WEAPON_STATE_IDLE && self->swing_type != LF_WEAPON_TYPE_BOW)
				end_swing(self);
			lf_session_post_message(self->session, "You stagger.");
		}
		self->was_staggered = staggered;
	}

	/* --- M12 (combat.techniques): how long attack is held, the charge --- */
	techniques = config_flag(self, "combat-techniques");
	if (self->held && self->state == LF_WEAPON_STATE_IDLE)
		self->held_time += delta;
	else if (!self->held)
		self->held_time = 0.0f;

	/* --- input to a new swing --- */
	if (self->state == LF_WEAPON_STATE_IDLE && !self->press_drew && self->pressed &&
	    lf_melee_get_weapon_type(self) == LF_WEAPON_TYPE_BOW && bow_drawback(self)) {
		/* M7: a bow with drawback draws on the press, whatever the swing
		 * mode (WeaponManager forces the bow's attack, no gesture) */
		start_swing(self, LF_SWING_DIRECTION_DOWN);
	} else if (self->state == LF_WEAPON_STATE_IDLE && !self->press_drew) {
		g_object_get(lf_session_get_config(self->session), "controls-weapon-swing-mode", &mode, NULL);
		switch ((LfWeaponSwingMode)mode) {
		case LF_WEAPON_SWING_MODE_CLICK:
			/* M12: with techniques a click swings on its release, charged
			 * when held long enough */
			if (techniques) {
				if (self->released) {
					self->charge_next = self->release_hold >= LF_WEAPON_TECHNIQUE_CHARGE_SECONDS;
					start_swing(self, LF_SWING_DIRECTION_NONE);
				}
			} else if (self->pressed) {
				start_swing(self, LF_SWING_DIRECTION_NONE);
			}
			break;
		case LF_WEAPON_SWING_MODE_HOLD:
			if (self->pressed || self->held)
				start_swing(self, LF_SWING_DIRECTION_NONE);
			break;
		case LF_WEAPON_SWING_MODE_VANILLA:
		default:
			if (self->held) {
				LfSwingDirection direction;

				direction = track_gesture(self);
				if (direction != LF_SWING_DIRECTION_NONE) {
					/* M12: held still long enough before the gesture */
					self->charge_next = techniques &&
					                    self->held_time >= LF_WEAPON_TECHNIQUE_CHARGE_SECONDS;
					start_swing(self, direction);
				}
			}
			break;
		}
	}
	self->pressed = FALSE;
	self->released = FALSE;
	self->charge_next = FALSE;
	if (self->state != LF_WEAPON_STATE_IDLE)
		self->held_time = 0.0f;

	/* --- animation and the hit --- */
	if (self->state == LF_WEAPON_STATE_IDLE)
		return;
	self->accum += delta;
	guard = 0;
	while (self->state != LF_WEAPON_STATE_IDLE && self->accum >= self->tick && guard < 64) {
		self->accum -= self->tick;
		guard++;
		if (!advance_frame(self))
			break;
		if (!self->damage_done && self->frame == hit_frame(self)) {
			self->damage_done = TRUE;
			resolve_hit(self);
		}
	}
}

gboolean
lf_melee_is_swinging(LfMelee *self)
{
	g_return_val_if_fail(LF_IS_MELEE(self), FALSE);
	return self->state != LF_WEAPON_STATE_IDLE;
}

LfWeaponState
lf_melee_get_weapon_state(LfMelee *self)
{
	g_return_val_if_fail(LF_IS_MELEE(self), LF_WEAPON_STATE_IDLE);
	return self->state;
}

gint
lf_melee_get_frame(LfMelee *self)
{
	g_return_val_if_fail(LF_IS_MELEE(self), 0);
	return self->frame;
}

/* 0 at the start, 1 at @last, 0.5 at @hit */
static gfloat
action_progress(
	gint frame,
	gint hit,
	gint last
){
	if (frame < 0)
		frame = 0;
	if (last < 1)
		return frame > 0 ? 1.0f : 0.0f;
	if (hit < 1)
		hit = 1;
	if (hit > last)
		hit = last;
	if (frame >= last)
		return 1.0f;
	if (frame <= hit)
		return 0.5f * (gfloat)frame / (gfloat)hit;
	return 0.5f + 0.5f * ((gfloat)(frame - hit) / (gfloat)(last - hit));
}

/*
 * lf_melee_get_action_progress:
 * The frame is the CIF pose. The hand-to-hand left swing reuses poses
 * on the way back, so its clock is the step, not the frame.
 */
gfloat
lf_melee_get_action_progress(LfMelee *self)
{
	gint index;
	gint last;
	gint hit;
	gboolean left_unarmed;

	g_return_val_if_fail(LF_IS_MELEE(self), -1.0f);

	if (self->state == LF_WEAPON_STATE_IDLE)
		return -1.0f;
	left_unarmed = (self->swing_type == LF_WEAPON_TYPE_MELEE ||
	                self->swing_type == LF_WEAPON_TYPE_WERECREATURE) &&
	               self->state == LF_WEAPON_STATE_STRIKE_LEFT;
	if (left_unarmed) {
		/* step counts advances of 0 1 2 3 4 2 1 0; the pose on screen
		 * is the previous one, and the eighth advance ends the swing.
		 * The hit is the first time that pose is frame 2. */
		index = self->step > 0 ? self->step - 1 : 0;
		last = LEFT_UNARMED_STEPS - 1;
		hit = 2;
	} else {
		index = self->frame;
		last = strike_frames(self) - 1;
		hit = hit_frame(self);
	}
	return action_progress(index, hit, last);
}

/* during a swing the swinging hand's weapon, else the next swing's */
LfWeaponType
lf_melee_get_weapon_type(LfMelee *self)
{
	LfItem *weapon;
	gboolean left;

	g_return_val_if_fail(LF_IS_MELEE(self), LF_WEAPON_TYPE_MELEE);

	if (self->state != LF_WEAPON_STATE_IDLE)
		return self->swing_type;
	resolve_hand(self, FALSE, &weapon, &left);
	return weapon_type_of(self, weapon);
}

LfItem *
lf_melee_get_weapon(LfMelee *self)
{
	LfItem *weapon;
	gboolean left;

	g_return_val_if_fail(LF_IS_MELEE(self), NULL);

	if (self->state != LF_WEAPON_STATE_IDLE)
		return self->swing_weapon;
	resolve_hand(self, FALSE, &weapon, &left);
	return weapon;
}

gboolean
lf_melee_is_left_hand(LfMelee *self)
{
	LfItem *weapon;
	gboolean left;

	g_return_val_if_fail(LF_IS_MELEE(self), FALSE);

	if (self->state != LF_WEAPON_STATE_IDLE)
		return self->swing_left;
	resolve_hand(self, FALSE, &weapon, &left);
	return left;
}

/*
 * lf_melee_get_off_hand:
 * M11 (U11.5): the hand that does not swing next, when both hold a
 * swinging weapon under dual-wield (the weapon view draws it idle).
 */
LfItem *
lf_melee_get_off_hand(
	LfMelee  *self,
	gboolean *out_left
){
	LfEquipTable *equipment;
	LfPlayer *player;
	LfItem *right;
	LfItem *left;
	LfItem *shown;

	g_return_val_if_fail(LF_IS_MELEE(self), NULL);

	if (out_left != NULL)
		*out_left = FALSE;
	player = get_player(self);
	equipment = player != NULL ? lf_entity_get_equipment(LF_ENTITY(player)) : NULL;
	if (equipment == NULL || get_handedness(self) != LF_HANDEDNESS_DUAL_WIELD)
		return NULL;
	right = usable_weapon(lf_equip_table_get_item(equipment, LF_EQUIP_SLOT_RIGHT_HAND));
	left = usable_weapon(lf_equip_table_get_item(equipment, LF_EQUIP_SLOT_LEFT_HAND));
	if (right == NULL || left == NULL || right == left)
		return NULL;
	if (lf_item_get_weapon_type(right) == LF_WEAPON_TYPE_BOW ||
	    lf_item_get_weapon_type(left) == LF_WEAPON_TYPE_BOW)
		return NULL;
	if (weapon_type_of(self, right) == LF_WEAPON_TYPE_WERECREATURE)
		return NULL;
	shown = lf_melee_get_weapon(self);
	if (shown == left) {
		return right;
	}
	if (out_left != NULL)
		*out_left = TRUE;
	return left;
}

/*
 * lf_melee_switch_hand:
 * DFU WeaponManager.ToggleHand without its equip delay.
 */
gboolean
lf_melee_switch_hand(LfMelee *self)
{
	LfPlayer *player;
	LfEquipTable *equipment;
	LfItem *left;

	g_return_val_if_fail(LF_IS_MELEE(self), FALSE);

	if (self->state != LF_WEAPON_STATE_IDLE || !switching_applies(self, get_handedness(self)))
		return FALSE;
	player = get_player(self);
	equipment = player != NULL ? lf_entity_get_equipment(LF_ENTITY(player)) : NULL;
	if (equipment == NULL)
		return FALSE;
	/* the left hand needs a weapon (a shield never swings) */
	left = usable_weapon(lf_equip_table_get_item(equipment, LF_EQUIP_SLOT_LEFT_HAND));
	if (!self->use_left && left == NULL)
		return FALSE;
	self->use_left = !self->use_left;
	lf_session_post_message(self->session, self->use_left ? "Using left hand." : "Using right hand.");
	return TRUE;
}

gboolean
lf_melee_get_using_left_hand(LfMelee *self)
{
	g_return_val_if_fail(LF_IS_MELEE(self), FALSE);

	return self->use_left;
}

gboolean
lf_melee_is_bow_drawn(LfMelee *self)
{
	g_return_val_if_fail(LF_IS_MELEE(self), FALSE);

	return self->state != LF_WEAPON_STATE_IDLE && self->swing_type == LF_WEAPON_TYPE_BOW &&
	       self->frame == LF_MELEE_BOW_DRAWN_FRAME && self->held && bow_drawback(self);
}

gboolean
lf_melee_lower_bow(LfMelee *self)
{
	g_return_val_if_fail(LF_IS_MELEE(self), FALSE);

	if (!lf_melee_is_bow_drawn(self))
		return FALSE;
	end_swing(self);
	return TRUE;
}

/* --- M12 (U12.2) --- */

LfWeaponTechnique
lf_melee_get_technique(LfMelee *self)
{
	g_return_val_if_fail(LF_IS_MELEE(self), LF_WEAPON_TECHNIQUE_NONE);

	return self->technique;
}

gfloat
lf_melee_get_charge(LfMelee *self)
{
	g_return_val_if_fail(LF_IS_MELEE(self), 0.0f);

	return self->held_time;
}

gboolean
lf_melee_attack_technique(
	LfMelee          *self,
	LfSwingDirection  direction
){
	g_return_val_if_fail(LF_IS_MELEE(self), FALSE);

	self->charge_next = TRUE;
	return start_swing(self, direction);
}

/* --- tab targeting --- */

void
lf_melee_set_aim_target(
	LfMelee  *self,
	LfEntity *target
){
	g_return_if_fail(LF_IS_MELEE(self));
	g_return_if_fail(target == NULL || LF_IS_ENTITY(target));
	g_weak_ref_set(&self->aim, target);
}

LfEntity *
lf_melee_get_aim_target(LfMelee *self)
{
	LfEntity *target;

	g_return_val_if_fail(LF_IS_MELEE(self), NULL);
	/* the session's entity manager keeps it alive while it is in the world */
	target = (LfEntity *)g_weak_ref_get(&self->aim);
	if (target != NULL)
		g_object_unref(target);
	return target;
}
