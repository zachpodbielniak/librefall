/*
 * lf-enemy-tactics.c - the tactics layer of the enemy AI
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M12 (U12.2), `ai.tactics`.  Re-derived from Daggerfall Online's
 * tactics brain (src/ai/tactics.js and src/ai/cover.js, MIT License,
 * Copyright (c) 2026 Lattymoy), on the enhanced combat AI's motor:
 *
 *   tokens   at most LF_TACTICS_MELEE_TOKENS foes hold a strike token
 *            on one target, LF_TACTICS_RANGED_TOKENS a ranged one; a
 *            holder steps in and strikes on DFU's own melee roll;
 *   ring     the rest wait just outside reach, each on its own slot
 *            around the target (slots spread apart and lean to the
 *            target's flanks and back), circling slowly; the longest
 *            waiter (one past LF_TACTICS_PATIENCE first) gets the next
 *            token, and a token held LF_TACTICS_TOKEN_LEASE without a
 *            blow is handed on; a target that turns its back on a
 *            waiting foe in reach, or walks up to it, gets struck;
 *   recover  after its blow a holder hops back out of reach for a beat
 *            and hands its token on;
 *   back off a foe that lost a quarter of its health within three
 *            seconds backs off past the ring for a while (once in ten
 *            seconds); a coward (an animal, a mage's or thief's kind)
 *            under a fifth of its health runs;
 *   shooters a ranged foe or caster with a token shoots from where it
 *            stands, or from a peek point beside its cover, then hides
 *            behind the cover (a pillar, a door frame, a large prop)
 *            for a moment; a target that closes in is kited away from
 *            once in a while; an ally in the line of fire holds the
 *            shot and the shooter sidesteps;
 *   allies   a foe that finds its target calls the allies within
 *            LF_TACTICS_ALERT_RADIUS that can hear it.
 *
 * Deterministic: every random draw comes from the entity manager's
 * LfRandom, peers are visited in the manager's order.  See
 * docs/combat/tactics.org.
 */

#include "librefall.h"
#include "entity/lf-entity-private.h"
#include "entity/lf-enemy-tactics-private.h"
#include "physics/lf-physics-private.h"
#include "combat/lf-casting-private.h"

#include <math.h>
#include <string.h>

/* DFU mobile ids of the cowardly classes (Daggerfall Online's call):
 * Mage, Sorcerer, Healer, Bard, Burglar, Acrobat, Thief */
static const gint coward_classes[] = { 128, 131, 132, 134, 135, 137, 138 };

/* the slots a foe on the ring may take: twelve around the target */
#define SLOT_COUNT (12)

void
lf_enemy_tactics_reset(LfEnemyTactics *tactics)
{
	gconstpointer alerted;

	alerted = tactics->alerted_key;
	memset(tactics, 0, sizeof(*tactics));
	tactics->tactic = LF_ENEMY_TACTIC_NONE;
	tactics->slot_drift = 1.0f;
	tactics->window_health = -1;
	tactics->alerted_key = alerted;
}

/* the AI's state of another entity when it is an enemy fighting @target */
static LfEnemyTactics *
peer_on(
	LfEntity *entity,
	LfEntity *me,
	LfEntity *target
){
	LfEnemyAi *ai;
	LfEnemyTactics *tactics;

	if (entity == me || !LF_IS_ENEMY(entity) || lf_entity_is_dead(entity))
		return NULL;
	ai = lf_enemy_get_ai(LF_ENEMY(entity));
	if (ai == NULL)
		return NULL;
	tactics = lf_enemy_ai_get_tactics_private(ai);
	if (tactics->target_key != (gconstpointer)target || tactics->tactic == LF_ENEMY_TACTIC_NONE)
		return NULL;
	return tactics;
}

/* a point @distance from @centre at @angle (sin on x, cos on z) */
static void
around(
	const gfloat *centre,
	gfloat        angle,
	gfloat        distance,
	gfloat       *out
){
	out[0] = centre[0] + sinf(angle) * distance;
	out[1] = centre[1];
	out[2] = centre[2] + cosf(angle) * distance;
}

/* the smallest difference between two angles in radians */
static gfloat
angle_gap(
	gfloat a,
	gfloat b
){
	gfloat d;

	d = fmodf(fabsf(a - b), 2.0f * (gfloat)G_PI);
	return d > (gfloat)G_PI ? 2.0f * (gfloat)G_PI - d : d;
}

/* the angle of @point around @centre */
static gfloat
angle_of(
	const gfloat *centre,
	const gfloat *point
){
	return atan2f(point[0] - centre[0], point[2] - centre[2]);
}

/*
 * pick_slot:
 * The ring's slot farthest (in angle) from every other waiting foe's,
 * leaning to the target's flanks and back (flanking) and to where the
 * foe already stands (no long walks round).
 */
static gfloat
pick_slot(
	LfEnemyTactics         *tactics,
	LfEntityManager        *manager,
	const LfTacticsContext *context
){
	gfloat facing;
	gfloat mine;
	gfloat best_angle;
	gfloat best_score;
	guint i;

	facing = (gfloat)(context->target_yaw * G_PI / 180.0);
	mine = angle_of(context->target_feet, context->feet);
	best_angle = mine;
	best_score = -G_MAXFLOAT;
	for (i = 0; i < SLOT_COUNT; i++) {
		gfloat angle;
		gfloat nearest;
		gfloat score;
		guint k;

		angle = (gfloat)i * 2.0f * (gfloat)G_PI / (gfloat)SLOT_COUNT;
		nearest = (gfloat)G_PI;
		for (k = 0; k < lf_entity_manager_get_count(manager); k++) {
			LfEnemyTactics *peer;
			gfloat other;

			peer = peer_on(lf_entity_manager_get_entity(manager, k), context->me, context->target);
			if (peer == NULL)
				continue;
			other = peer->has_slot ? peer->slot_angle : angle;
			if (!peer->has_slot) {
				gfloat feet[3];

				lf_entity_get_position(lf_entity_manager_get_entity(manager, k), feet);
				other = angle_of(context->target_feet, feet);
			}
			nearest = MIN(nearest, angle_gap(angle, other));
		}
		/* spread first, then the flanks (away from the facing), then near */
		score = nearest * 2.0f + angle_gap(angle, facing) * 0.5f - angle_gap(angle, mine) * 0.6f;
		if (score > best_score) {
			best_score = score;
			best_angle = angle;
		}
	}
	tactics->has_slot = TRUE;
	tactics->slot_drift = lf_random_range(lf_entity_manager_get_random(manager), 0, 2) == 0 ? 1.0f : -1.0f;
	return best_angle;
}

/* the number of tokens on the target and whether @ai waited longest */
static void
count_board(
	LfEnemyTactics         *tactics,
	LfEntityManager        *manager,
	const LfTacticsContext *context,
	gboolean                ranged,
	guint                  *out_holders,
	gboolean               *out_longest
){
	guint holders;
	gboolean longest;
	guint i;

	holders = 0;
	longest = TRUE;
	for (i = 0; i < lf_entity_manager_get_count(manager); i++) {
		LfEntity *other;
		LfEnemyTactics *peer;

		other = lf_entity_manager_get_entity(manager, i);
		peer = peer_on(other, context->me, context->target);
		if (peer == NULL)
			continue;
		if (ranged ? peer->ranged_token : peer->token) {
			holders++;
			continue;
		}
		if (ranged)
			continue;
		/* a longer waiter (ties: the lower load id) goes first */
		if (peer->waiting > tactics->waiting ||
		    (peer->waiting == tactics->waiting &&
		     lf_entity_get_load_id(other) < lf_entity_get_load_id(context->me)))
			longest = FALSE;
	}
	*out_holders = holders;
	*out_longest = longest;
}

/* the target's back is turned on @feet */
static gboolean
back_turned(
	const LfTacticsContext *context
){
	gfloat facing;
	gfloat towards;

	facing = (gfloat)(context->target_yaw * G_PI / 180.0);
	towards = angle_of(context->target_feet, context->feet);
	return angle_gap(facing, towards) * 180.0f / (gfloat)G_PI > LF_TACTICS_BACK_TURNED;
}

/* away from the target by @distance from where the foe stands */
static void
away(
	const LfTacticsContext *context,
	gfloat                  distance,
	gfloat                 *out
){
	gfloat angle;

	angle = angle_of(context->target_feet, context->feet);
	around(context->feet, angle, distance, out);
}

static gboolean
is_coward(LfEntity *me)
{
	const LfMobileEnemy *definition;
	guint i;

	if (!LF_IS_ENEMY(me))
		return FALSE;
	definition = lf_enemy_get_definition(LF_ENEMY(me));
	if (definition->affinity == LF_MOBILE_AFFINITY_ANIMAL)
		return TRUE;
	for (i = 0; i < G_N_ELEMENTS(coward_classes); i++)
		if (definition->id == coward_classes[i])
			return TRUE;
	return FALSE;
}

/*
 * shooter_order:
 * Ranged tokens, kiting, cover between shots and the ally in the line.
 */
static void
shooter_order(
	LfEnemyTactics         *tactics,
	LfEnemyAi              *ai,
	LfEntityManager        *manager,
	const LfTacticsContext *context,
	LfTacticsOrder         *out
){
	LfRandom *random;
	guint holders;
	gboolean longest;
	gfloat target_eye[3];

	random = lf_entity_manager_get_random(manager);
	if (!tactics->ranged_token) {
		count_board(tactics, manager, context, TRUE, &holders, &longest);
		if (holders < LF_TACTICS_RANGED_TOKENS)
			tactics->ranged_token = TRUE;
	}

	/* --- kiting a target that closed in (one burst, then a cooldown) --- */
	if (tactics->tactic == LF_ENEMY_TACTIC_KITE && tactics->timer > 0.0f &&
	    context->distance < LF_TACTICS_KITE_OUT) {
		out->tactic = LF_ENEMY_TACTIC_KITE;
		out->has_goal = TRUE;
		away(context, 2.0f, out->goal);
		out->speed_share = 1.0f;
		out->face_target = FALSE;
		return;
	}
	if (tactics->tactic == LF_ENEMY_TACTIC_KITE)
		tactics->kite_cooldown = LF_TACTICS_KITE_COOLDOWN;
	if (context->distance < LF_TACTICS_KITE_IN && tactics->kite_cooldown <= 0.0f) {
		tactics->timer = LF_TACTICS_KITE_MAX;
		out->tactic = LF_ENEMY_TACTIC_KITE;
		out->has_goal = TRUE;
		away(context, 2.0f, out->goal);
		out->speed_share = 1.0f;
		out->face_target = FALSE;
		return;
	}
	/* caught: it fights hand to hand */
	if (context->distance < LF_TACTICS_KITE_IN) {
		out->tactic = LF_ENEMY_TACTIC_ENGAGE;
		out->may_strike = TRUE;
		return;
	}

	/* --- the cover between shots --- */
	if (tactics->cover_search <= 0.0f) {
		gfloat eye_height;
		gfloat feet[3];

		tactics->cover_search = LF_TACTICS_COVER_SEARCH;
		lf_entity_get_position(context->target, target_eye);
		target_eye[1] += 1.5f;
		lf_entity_get_position(context->me, feet);
		eye_height = 1.2f;
		tactics->has_cover = lf_enemy_tactics_find_cover(
			lf_entity_manager_get_collision_world(manager), lf_entity_manager_get_config(manager),
			feet, target_eye, eye_height, tactics->cover, tactics->peek);
	}
	if (context->shot && tactics->has_cover) {
		tactics->timer = lf_random_float_range(random, LF_TACTICS_COVER_MIN, LF_TACTICS_COVER_MAX);
		tactics->tactic = LF_ENEMY_TACTIC_COVER;
	}
	if (tactics->tactic == LF_ENEMY_TACTIC_COVER && tactics->timer > 0.0f && tactics->has_cover) {
		out->tactic = LF_ENEMY_TACTIC_COVER;
		out->has_goal = TRUE;
		memcpy(out->goal, tactics->cover, sizeof(out->goal));
		out->speed_share = 1.0f;
		out->face_target = TRUE;
		return;
	}

	/* --- shooting: from the peek point beside the cover, or here --- */
	out->tactic = tactics->has_cover ? LF_ENEMY_TACTIC_PEEK : LF_ENEMY_TACTIC_ENGAGE;
	if (tactics->has_cover) {
		out->has_goal = TRUE;
		memcpy(out->goal, tactics->peek, sizeof(out->goal));
		out->speed_share = 1.0f;
		out->face_target = TRUE;
	}
	out->may_shoot = tactics->ranged_token && context->in_sight;
	out->may_strike = TRUE;
	if (out->may_shoot) {
		gfloat from[3];
		gfloat to[3];

		memcpy(from, context->feet, sizeof(from));
		memcpy(to, context->target_feet, sizeof(to));
		from[1] += 1.0f;
		to[1] += 1.0f;
		if (lf_enemy_tactics_ally_in_line(ai, manager, from, to)) {
			gfloat angle;

			/* an ally in the line of fire: hold, step aside */
			out->may_shoot = FALSE;
			angle = angle_of(context->target_feet, context->feet) + (gfloat)G_PI * 0.5f * tactics->slot_drift;
			out->has_goal = TRUE;
			around(context->feet, angle, 1.5f, out->goal);
			out->speed_share = LF_TACTICS_STEP_SPEED;
			out->face_target = TRUE;
		}
	}
}

void
lf_enemy_tactics_decide(
	LfEnemyTactics         *tactics,
	LfEnemyAi              *ai,
	LfEntityManager        *manager,
	const LfTacticsContext *context,
	gfloat                  delta,
	LfTacticsOrder         *out
){
	LfRandom *random;
	gfloat ring;
	guint holders;
	gboolean longest;

	g_return_if_fail(tactics != NULL && context != NULL && out != NULL);

	memset(out, 0, sizeof(*out));
	out->tactic = LF_ENEMY_TACTIC_NONE;
	out->may_strike = TRUE;
	out->may_shoot = TRUE;
	out->speed_share = 1.0f;
	random = lf_entity_manager_get_random(manager);

	/* --- a new target starts afresh --- */
	if (tactics->target_key != (gconstpointer)context->target) {
		lf_enemy_tactics_reset(tactics);
		tactics->target_key = context->target;
	}

	/* --- timers --- */
	tactics->timer = MAX(tactics->timer - delta, 0.0f);
	tactics->backoff_cooldown = MAX(tactics->backoff_cooldown - delta, 0.0f);
	tactics->kite_cooldown = MAX(tactics->kite_cooldown - delta, 0.0f);
	tactics->cover_search = MAX(tactics->cover_search - delta, 0.0f);
	tactics->window_timer -= delta;
	if (tactics->window_timer <= 0.0f || tactics->window_health < 0) {
		tactics->window_health = context->health;
		tactics->window_timer = LF_TACTICS_HURT_WINDOW;
	}

	/* --- out of the fight: the classic motor pursues --- */
	if (context->target == NULL || !context->in_sight ||
	    context->distance > (context->shooter ? LF_ENEMY_AI_MAX_RANGED_DISTANCE : LF_TACTICS_ENGAGE_RANGE)) {
		gconstpointer key;

		/* a running coward keeps running out of sight */
		if (tactics->tactic == LF_ENEMY_TACTIC_FLEE && tactics->timer > 0.0f && context->target != NULL) {
			out->tactic = LF_ENEMY_TACTIC_FLEE;
			out->has_goal = TRUE;
			away(context, 3.0f, out->goal);
			out->may_strike = FALSE;
			out->may_shoot = FALSE;
			return;
		}
		key = tactics->target_key;
		lf_enemy_tactics_reset(tactics);
		tactics->target_key = key;
		return;
	}

	/* --- a coward at low health runs --- */
	if (is_coward(context->me) && context->max_health > 0 &&
	    (gfloat)context->health < LF_TACTICS_FLEE_SHARE * (gfloat)context->max_health &&
	    tactics->tactic != LF_ENEMY_TACTIC_FLEE) {
		tactics->tactic = LF_ENEMY_TACTIC_FLEE;
		tactics->timer = LF_TACTICS_FLEE_SECONDS;
		tactics->token = FALSE;
		tactics->ranged_token = FALSE;
	}
	if (tactics->tactic == LF_ENEMY_TACTIC_FLEE && tactics->timer > 0.0f) {
		out->tactic = LF_ENEMY_TACTIC_FLEE;
		out->has_goal = TRUE;
		away(context, 3.0f, out->goal);
		out->may_strike = FALSE;
		out->may_shoot = FALSE;
		return;
	}

	/* --- hurt badly in a short time: back off --- */
	if (tactics->backoff_cooldown <= 0.0f && context->max_health > 0 &&
	    (gfloat)(tactics->window_health - context->health) >=
	    LF_TACTICS_HURT_SHARE * (gfloat)context->max_health) {
		tactics->tactic = LF_ENEMY_TACTIC_BACK_OFF;
		tactics->timer = LF_TACTICS_BACKOFF;
		tactics->backoff_cooldown = LF_TACTICS_BACKOFF_COOLDOWN;
		tactics->token = FALSE;
		tactics->window_health = context->health;
	}
	ring = context->reach + LF_TACTICS_RING_GAP;
	if (tactics->tactic == LF_ENEMY_TACTIC_BACK_OFF && tactics->timer > 0.0f) {
		gfloat angle;

		if (!tactics->has_slot)
			tactics->slot_angle = angle_of(context->target_feet, context->feet);
		tactics->has_slot = TRUE;
		tactics->slot_angle += tactics->slot_drift * LF_TACTICS_SLOT_TURN * delta;
		angle = tactics->slot_angle;
		out->tactic = LF_ENEMY_TACTIC_BACK_OFF;
		out->has_goal = TRUE;
		around(context->target_feet, angle, ring + LF_TACTICS_BACKOFF_GAP, out->goal);
		out->speed_share = LF_TACTICS_STEP_SPEED;
		out->may_strike = FALSE;
		out->face_target = TRUE;
		return;
	}

	/* --- shooters --- */
	if (context->shooter) {
		tactics->token = FALSE;
		shooter_order(tactics, ai, manager, context, out);
		tactics->tactic = out->tactic;
		return;
	}

	/* --- the blow went out: hop back and hand the token on --- */
	if (tactics->token && context->struck) {
		tactics->token = FALSE;
		tactics->waiting = 0.0f;
		tactics->tactic = LF_ENEMY_TACTIC_RECOVER;
		tactics->timer = lf_random_float_range(random, LF_TACTICS_RECOVER_MIN, LF_TACTICS_RECOVER_MAX);
	}
	if (tactics->tactic == LF_ENEMY_TACTIC_RECOVER && tactics->timer > 0.0f && context->attacking) {
		/* the blow plays out where it was struck before the hop */
		tactics->timer += delta;
		out->tactic = LF_ENEMY_TACTIC_RECOVER;
		out->may_strike = FALSE;
		out->may_shoot = FALSE;
		out->face_target = TRUE;
		return;
	}
	if (tactics->tactic == LF_ENEMY_TACTIC_RECOVER && tactics->timer > 0.0f) {
		out->tactic = LF_ENEMY_TACTIC_RECOVER;
		out->has_goal = TRUE;
		away(context, 1.5f, out->goal);
		out->speed_share = LF_TACTICS_STEP_SPEED;
		out->may_strike = FALSE;
		out->face_target = TRUE;
		return;
	}

	/* --- a token: in and strike; one held too long without a blow is
	 * handed on (a holder that cannot reach its target) --- */
	if (tactics->token) {
		tactics->held += delta;
		if (tactics->held > LF_TACTICS_TOKEN_LEASE) {
			tactics->token = FALSE;
			tactics->waiting = 0.0f;
			tactics->has_slot = FALSE;
		}
	}
	if (!tactics->token) {
		count_board(tactics, manager, context, FALSE, &holders, &longest);
		/* the longest waiter goes next; one past its patience first */
		if (holders < LF_TACTICS_MELEE_TOKENS && (longest || tactics->waiting >= LF_TACTICS_PATIENCE)) {
			tactics->token = TRUE;
			tactics->held = 0.0f;
		}
	}
	if (tactics->token) {
		tactics->has_slot = FALSE;
		tactics->tactic = LF_ENEMY_TACTIC_ENGAGE;
		out->tactic = LF_ENEMY_TACTIC_ENGAGE;
		/* an ally between it and the target: round it */
		if (context->distance > context->reach) {
			gfloat from[3];
			gfloat to[3];

			memcpy(from, context->feet, sizeof(from));
			memcpy(to, context->target_feet, sizeof(to));
			from[1] += 0.8f;
			to[1] += 0.8f;
			if (lf_enemy_tactics_ally_in_line(ai, manager, from, to)) {
				gfloat angle;

				angle = angle_of(context->target_feet, context->feet) + 0.6f * tactics->slot_drift;
				out->has_goal = TRUE;
				around(context->target_feet, angle, MAX(context->distance - 0.5f, context->reach), out->goal);
				out->speed_share = 1.0f;
				out->face_target = TRUE;
			}
		}
		return;
	}

	/* --- the ring: wait on a slot, circling --- */
	tactics->waiting += delta;
	if (!tactics->has_slot)
		tactics->slot_angle = pick_slot(tactics, manager, context);
	tactics->slot_angle += tactics->slot_drift * LF_TACTICS_SLOT_TURN * delta;
	tactics->tactic = LF_ENEMY_TACTIC_RING;
	out->tactic = LF_ENEMY_TACTIC_RING;
	out->has_goal = TRUE;
	around(context->target_feet, tactics->slot_angle, ring, out->goal);
	out->speed_share = lf_entity_distance_xz(out->goal, context->feet) > 1.0f ? LF_TACTICS_STEP_SPEED
	                                                                          : LF_TACTICS_CIRCLE_SPEED;
	out->face_target = TRUE;
	/* a target that walks up to a waiting foe, or turns its back on one
	 * in reach, gets struck */
	out->may_strike = context->distance < context->reach * 0.8f ||
	                  (back_turned(context) && context->distance <= context->reach);
}

guint
lf_enemy_tactics_alert_allies(
	LfEnemyAi       *ai,
	LfEntityManager *manager,
	LfEntity        *target
){
	LfCollisionWorld *collision;
	LfEntity *me;
	gfloat centre[3];
	guint answered;
	guint i;

	me = NULL;
	for (i = 0; i < lf_entity_manager_get_count(manager); i++) {
		LfEntity *entity;

		entity = lf_entity_manager_get_entity(manager, i);
		if (LF_IS_ENEMY(entity) && lf_enemy_get_ai(LF_ENEMY(entity)) == ai) {
			me = entity;
			break;
		}
	}
	if (me == NULL || target == NULL)
		return 0;
	collision = lf_entity_manager_get_collision_world(manager);
	lf_entity_get_position(me, centre);
	centre[1] += 0.8f;
	answered = 0;
	for (i = 0; i < lf_entity_manager_get_count(manager); i++) {
		LfEntity *other;
		LfEnemyAi *other_ai;
		gfloat other_centre[3];
		gfloat direction[3];
		gfloat distance;
		guint k;

		other = lf_entity_manager_get_entity(manager, i);
		if (other == me || other == target || !LF_IS_ENEMY(other) || lf_entity_is_dead(other))
			continue;
		if (lf_entity_get_team(other) != lf_entity_get_team(me) || !lf_enemy_is_hostile(LF_ENEMY(other)))
			continue;
		other_ai = lf_enemy_get_ai(LF_ENEMY(other));
		if (other_ai == NULL || lf_enemy_ai_get_target(other_ai) != NULL)
			continue;
		lf_entity_get_position(other, other_centre);
		other_centre[1] += 0.8f;
		distance = lf_entity_distance(centre, other_centre);
		if (distance > LF_TACTICS_ALERT_RADIUS)
			continue;
		/* the call is blocked by walls (static geometry), not by doors */
		if (collision != NULL && distance > 1e-3f) {
			LfCollisionHit hit;

			for (k = 0; k < 3; k++)
				direction[k] = (other_centre[k] - centre[k]) / distance;
			if (lf_collision_world_raycast(collision, centre, direction, distance, &hit) &&
			    hit.object_load_id == LF_SCENE_OBJECT_LOAD_ID_NONE)
				continue;
		}
		lf_enemy_ai_set_target(other_ai, target);
		lf_enemy_ai_get_tactics_private(other_ai)->alerted_key = target;
		answered++;
	}
	return answered;
}

gboolean
lf_enemy_tactics_ally_in_line(
	LfEnemyAi       *ai,
	LfEntityManager *manager,
	const gfloat    *from,
	const gfloat    *to
){
	gfloat direction[3];
	gfloat length;
	guint i;

	length = lf_entity_distance(from, to);
	if (length < 1e-3f)
		return FALSE;
	for (i = 0; i < 3; i++)
		direction[i] = (to[i] - from[i]) / length;
	for (i = 0; i < lf_entity_manager_get_count(manager); i++) {
		LfEntity *other;
		gfloat at;

		other = lf_entity_manager_get_entity(manager, i);
		if (!LF_IS_ENEMY(other) || lf_entity_is_dead(other) || lf_enemy_get_ai(LF_ENEMY(other)) == ai)
			continue;
		/* the target itself ends the line */
		at = lf_casting_sweep_entity(other, from, direction, 0.15f, length - 0.5f);
		if (at >= 0.0f && at < length - 0.5f)
			return TRUE;
	}
	return FALSE;
}

/* nothing of the world (or a prop with the option) between @a and @b */
static gboolean
clear_line(
	LfCollisionWorld *collision,
	LfConfig         *config,
	const gfloat     *a,
	const gfloat     *b
){
	gfloat direction[3];
	gfloat length;
	guint i;

	length = lf_entity_distance(a, b);
	if (length < 1e-3f)
		return TRUE;
	for (i = 0; i < 3; i++)
		direction[i] = (b[i] - a[i]) / length;
	if (lf_collision_world_raycast_solid(collision, a, direction, length, NULL))
		return FALSE;
	return !lf_prop_cover_blocks(config, collision, a, direction, length, NULL);
}

/* a foe can stand at @point: ground near @feet's height, a clear walk there */
static gboolean
reachable(
	LfCollisionWorld *collision,
	const gfloat     *feet,
	const gfloat     *point,
	gfloat           *out_ground
){
	gfloat probe[3];
	gfloat knee_a[3];
	gfloat knee_b[3];
	gfloat ground;

	memcpy(probe, point, sizeof(probe));
	probe[1] = feet[1] + 0.5f;
	if (!lf_collision_world_probe_ground(collision, probe, 1.5f, &ground) || fabsf(ground - feet[1]) > 0.6f)
		return FALSE;
	memcpy(knee_a, feet, sizeof(knee_a));
	memcpy(knee_b, point, sizeof(knee_b));
	knee_a[1] = feet[1] + 0.6f;
	knee_b[1] = feet[1] + 0.6f;
	if (!clear_line(collision, NULL, knee_a, knee_b))
		return FALSE;
	/* room for the body there */
	probe[1] = ground + 0.05f;
	if (!lf_collision_world_can_stand(collision, probe, LF_ENEMY_AI_RADIUS, 1.0f))
		return FALSE;
	*out_ground = ground;
	return TRUE;
}

gboolean
lf_enemy_tactics_find_cover(
	LfCollisionWorld *collision,
	LfConfig         *config,
	const gfloat     *feet,
	const gfloat     *threat_eye,
	gfloat            eye_height,
	gfloat           *out_cover,
	gfloat           *out_peek
){
	static const gfloat radii[3] = { 1.5f, 3.0f, 4.5f };
	gfloat best_score;
	gboolean found;
	guint r;
	guint d;

	if (collision == NULL)
		return FALSE;
	best_score = G_MAXFLOAT;
	found = FALSE;
	for (r = 0; r < G_N_ELEMENTS(radii); r++) {
		for (d = 0; d < 16; d++) {
			gfloat angle;
			gfloat point[3];
			gfloat eye[3];
			gfloat ground;
			gfloat to_threat;
			gfloat side;
			gfloat score;
			guint s;

			angle = (gfloat)d * 2.0f * (gfloat)G_PI / 16.0f;
			around(feet, angle, radii[r], point);
			if (!reachable(collision, feet, point, &ground))
				continue;
			point[1] = ground;
			memcpy(eye, point, sizeof(eye));
			eye[1] += eye_height;
			/* hidden from the threat? */
			if (clear_line(collision, config, threat_eye, eye))
				continue;
			/* a peek point a step to either side that sees it */
			to_threat = atan2f(threat_eye[0] - point[0], threat_eye[2] - point[2]);
			for (s = 0; s < 2; s++) {
				gfloat peek[3];
				gfloat peek_eye[3];
				gfloat peek_ground;

				side = to_threat + (s == 0 ? 1.0f : -1.0f) * (gfloat)G_PI * 0.5f;
				around(point, side, LF_TACTICS_PEEK_STEP, peek);
				if (!reachable(collision, point, peek, &peek_ground))
					continue;
				peek[1] = peek_ground;
				memcpy(peek_eye, peek, sizeof(peek_eye));
				peek_eye[1] += eye_height;
				if (!clear_line(collision, config, threat_eye, peek_eye))
					continue;
				/* the nearest, keeping the bow's band */
				score = radii[r];
				if (lf_entity_distance_xz(point, threat_eye) < LF_ENEMY_AI_MIN_RANGED_DISTANCE)
					score += 10.0f;
				if (score < best_score) {
					best_score = score;
					found = TRUE;
					memcpy(out_cover, point, sizeof(gfloat) * 3);
					memcpy(out_peek, peek, sizeof(gfloat) * 3);
				}
				break;
			}
		}
		/* nearer rings first: one found is the nearest */
		if (found)
			break;
	}
	return found;
}
