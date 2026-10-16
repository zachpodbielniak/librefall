/*
 * lf-mobile-npc.c - a townsperson walking the city navigation grid
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * U6.3 (m6-npcs).  Ports Daggerfall Unity's MobilePersonMotor (MIT
 * License, Copyright (C) 2009-2023 Daggerfall Workshop): the three
 * states (seeking a tile, moving forward, idle), the tile choice
 * (follow the current heading, turn at random now and then, prefer the
 * best neighbour when the next tile is worse than the current one),
 * the occupied flags, IsDirectionClear's ray against the scene, going
 * idle in front of a still player, and the seek and move counters the
 * population manager reads.  Two deliberate differences: the "best
 * neighbour" search looks at all four directions (Daggerfall Unity's
 * Enumerable.Range(0, 3) never considers west), and a walker can flee
 * (it prefers tiles away from a crime for a while; Daggerfall Unity's
 * townsfolk do not react).  Every roll comes from the random source the
 * manager passes.  See docs/entity/npcs.org.
 */

#include "librefall.h"
#include "entity/lf-npc-private.h"

#include <math.h>
#include <string.h>

/* MobilePersonMotor.MobileDirection (grid steps) */
enum {
	DIRECTION_NORTH = 0,   /* row - 1, engine -Z */
	DIRECTION_SOUTH = 1,   /* row + 1, engine +Z */
	DIRECTION_EAST = 2,    /* column + 1, engine +X */
	DIRECTION_WEST = 3,    /* column - 1, engine -X */
	N_DIRECTIONS = 4
};

/* arriving this close to the target ends a step (MovingForward) */
#define ARRIVAL_DISTANCE (0.1f)

/* IsDirectionClear casts from about the waist (the mobile's transform) */
#define CAST_HEIGHT      (1.0f)
/* ... to just above the target tile's ground, to catch stairs */
#define CAST_TARGET_LIFT (0.1f)

struct _LfMobileNpc {
	GObject           parent_instance;

	LfNpc            *npc;          /* owned */
	gint              cell[2];      /* current tile, -1 when off the grid */
	gint              target[2];    /* tile walked to, -1 when none */
	gfloat            target_position[3];
	gint              direction;    /* -1 until the first update picks one */
	gfloat            yaw;
	LfMobileNpcState  state;
	gboolean          idle;
	guint             seek_count;
	guint             move_count;
	gfloat            anim_time;

	/* what the manager tells it about the world each tick */
	gfloat            player[3];
	gboolean          have_player;
	gboolean          stopping;
	LfCollisionWorld *collision;    /* owned, nullable */

	/* fleeing a crime */
	gfloat            flee_time;
	gfloat            flee_from[3];
};

G_DEFINE_FINAL_TYPE(LfMobileNpc, lf_mobile_npc, G_TYPE_OBJECT)

static void
lf_mobile_npc_dispose(GObject *object)
{
	LfMobileNpc *self;

	self = LF_MOBILE_NPC(object);
	g_clear_object(&self->npc);
	g_clear_object(&self->collision);
	G_OBJECT_CLASS(lf_mobile_npc_parent_class)->dispose(object);
}

static void
lf_mobile_npc_class_init(LfMobileNpcClass *klass)
{
	G_OBJECT_CLASS(klass)->dispose = lf_mobile_npc_dispose;
}

static void
lf_mobile_npc_init(LfMobileNpc *self)
{
	self->cell[0] = -1;
	self->cell[1] = -1;
	self->target[0] = -1;
	self->target[1] = -1;
	self->direction = -1;
	self->state = LF_MOBILE_NPC_STATE_SEEKING;
}

/*
 * lf_mobile_npc_new:
 * MobilePersonMotor.InitMotor: no heading yet (the first update rolls
 * one), seeking, counters at zero; the target is where it stands.
 */
LfMobileNpc *
lf_mobile_npc_new(
	LfNpc *npc,
	gint   x,
	gint   y
){
	LfMobileNpc *self;

	g_return_val_if_fail(LF_IS_NPC(npc), NULL);

	self = (LfMobileNpc *)g_object_new(LF_TYPE_MOBILE_NPC, NULL);
	self->npc = (LfNpc *)g_object_ref(npc);
	self->cell[0] = x;
	self->cell[1] = y;
	lf_npc_get_position(npc, self->target_position);
	return self;
}

LfNpc *
lf_mobile_npc_get_npc(LfMobileNpc *self)
{
	g_return_val_if_fail(LF_IS_MOBILE_NPC(self), NULL);

	return self->npc;
}

gfloat
lf_mobile_npc_get_yaw(LfMobileNpc *self)
{
	g_return_val_if_fail(LF_IS_MOBILE_NPC(self), 0.0f);

	return self->yaw;
}

gboolean
lf_mobile_npc_is_walking(LfMobileNpc *self)
{
	g_return_val_if_fail(LF_IS_MOBILE_NPC(self), FALSE);

	return !self->idle && self->state == LF_MOBILE_NPC_STATE_MOVING;
}

/* --- headings and tiles --- */

/* SetFacing: north looks along engine -Z (yaw 180), east along +X (90) */
static void
set_facing(
	LfMobileNpc *self,
	gint         direction
){
	static const gfloat yaws[N_DIRECTIONS] = { 180.0f, 0.0f, 90.0f, 270.0f };

	self->direction = direction;
	self->yaw = yaws[direction];
}

/* GetNextNavPosition */
static void
next_cell(
	const LfMobileNpc *self,
	gint               direction,
	gint              *x,
	gint              *y
){
	*x = self->cell[0];
	*y = self->cell[1];
	switch (direction) {
	case DIRECTION_NORTH:
		(*y)--;
		break;
	case DIRECTION_SOUTH:
		(*y)++;
		break;
	case DIRECTION_EAST:
		(*x)++;
		break;
	default:
		(*x)--;
		break;
	}
}

/* GetNextNavPositionWeight: occupied tiles weigh nothing */
static guint
next_weight(
	LfMobileNpc      *self,
	LfCityNavigation *navigation,
	gint              direction
){
	gint x;
	gint y;

	if (self->cell[0] < 0 || self->cell[1] < 0)
		return 0;
	next_cell(self, direction, &x, &y);
	if (lf_city_navigation_is_occupied(navigation, x, y))
		return 0;
	return lf_city_navigation_get_weight(navigation, x, y);
}

/*
 * direction_clear:
 * IsDirectionClear: a ray from the walker's waist to just above the
 * next tile must not hit the town's geometry (walls, stairs, props).
 * The terrain is ignored: towns stand on flattened ground.  Without a
 * collision world every direction is clear.
 */
static gboolean
direction_clear(
	LfMobileNpc      *self,
	LfCityNavigation *navigation,
	gint              direction
){
	LfCollisionHit hit;
	gfloat from[3];
	gfloat to[3];
	gfloat ray[3];
	gfloat length;
	gint x;
	gint y;

	if (self->collision == NULL)
		return TRUE;

	next_cell(self, direction, &x, &y);
	lf_city_navigation_cell_to_world(navigation, x, y, to);
	to[1] += CAST_TARGET_LIFT;
	lf_npc_get_position(self->npc, from);
	from[1] += CAST_HEIGHT;
	ray[0] = to[0] - from[0];
	ray[1] = to[1] - from[1];
	ray[2] = to[2] - from[2];
	length = sqrtf(ray[0] * ray[0] + ray[1] * ray[1] + ray[2] * ray[2]);
	if (length <= 0.0f)
		return TRUE;
	if (!lf_collision_world_raycast(self->collision, from, ray, length, &hit))
		return TRUE;
	return hit.terrain;
}

/*
 * set_target:
 * SetTargetPosition: the next tile in the heading becomes the target
 * (its centre on the ground), the walker takes it over and releases the
 * tile it leaves, and starts moving.
 */
static void
set_target(
	LfMobileNpc      *self,
	LfCityNavigation *navigation
){
	gint x;
	gint y;

	next_cell(self, self->direction, &x, &y);
	lf_city_navigation_set_occupied(navigation, self->cell[0], self->cell[1], FALSE);
	if (self->target[0] >= 0)
		lf_city_navigation_set_occupied(navigation, self->target[0], self->target[1], FALSE);
	self->target[0] = x;
	self->target[1] = y;
	lf_city_navigation_cell_to_world(navigation, x, y, self->target_position);
	lf_city_navigation_set_occupied(navigation, x, y, TRUE);
	self->state = LF_MOBILE_NPC_STATE_MOVING;
	self->seek_count = 0;
}

/* the squared distance from @from after one step in @direction */
static gfloat
flee_score(
	LfMobileNpc      *self,
	LfCityNavigation *navigation,
	gint              direction
){
	gfloat where[3];
	gfloat dx;
	gfloat dz;
	gint x;
	gint y;

	next_cell(self, direction, &x, &y);
	lf_city_navigation_cell_to_world(navigation, x, y, where);
	dx = where[0] - self->flee_from[0];
	dz = where[2] - self->flee_from[2];
	return dx * dx + dz * dz;
}

/*
 * seek:
 * SeekingTile.  A failed seek (a random turn into a wall or water) just
 * counts; the next tick tries again and the manager recycles walkers
 * that keep failing.
 */
static void
seek(
	LfMobileNpc      *self,
	LfCityNavigation *navigation,
	LfRandom         *random
){
	guint weights[N_DIRECTIONS];
	guint current;
	guint target_weight;
	gint d;

	self->seek_count++;

	/* --- InitNavPosition: back on the grid from the position --- */
	if (self->cell[0] < 0 || self->cell[1] < 0) {
		gfloat feet[3];
		gint x;
		gint y;

		lf_npc_get_position(self->npc, feet);
		if (!lf_city_navigation_world_to_cell(navigation, feet, &x, &y))
			return;
		self->cell[0] = x;
		self->cell[1] = y;
	}

	for (d = 0; d < N_DIRECTIONS; d++)
		weights[d] = next_weight(self, navigation, d);
	current = lf_city_navigation_get_weight(navigation, self->cell[0], self->cell[1]);

	/* --- fleeing: the free tile farthest from the crime --- */
	if (self->flee_time > 0.0f) {
		gfloat best_score;
		gint best;

		best = -1;
		best_score = 0.0f;
		for (d = 0; d < N_DIRECTIONS; d++) {
			gfloat score;

			if (weights[d] == 0 || !direction_clear(self, navigation, d))
				continue;
			score = flee_score(self, navigation, d);
			if (best < 0 || score > best_score) {
				best = d;
				best_score = score;
			}
		}
		if (best >= 0) {
			set_facing(self, best);
			set_target(self, navigation);
		}
		return;
	}

	target_weight = direction_clear(self, navigation, self->direction) ?
	                weights[self->direction] : 0;

	/* a small chance to turn anyway keeps the walks shuffled */
	if (lf_random_float_range(random, 0.0f, 1.0f) < LF_NPC_MOBILE_RANDOM_TURN)
		target_weight = 0;

	/* --- blocked ahead: any valid random direction --- */
	if (target_weight == 0) {
		d = lf_random_range(random, 0, N_DIRECTIONS);
		if (weights[d] == 0 || !direction_clear(self, navigation, d))
			return;
		set_facing(self, d);
		set_target(self, navigation);
		return;
	}

	/* --- a worse tile ahead: usually head for the best neighbour, ties
	 * broken by a random order (so walkers follow roads) --- */
	if (target_weight < current &&
	    lf_random_float_range(random, 0.0f, 1.0f) > LF_NPC_MOBILE_DOWNGRADE) {
		gint order[N_DIRECTIONS] = { 0, 1, 2, 3 };
		guint best_weight;
		gint best;
		gint i;

		for (i = N_DIRECTIONS - 1; i > 0; i--) {
			gint j;
			gint swap;

			j = lf_random_range(random, 0, i + 1);
			swap = order[i];
			order[i] = order[j];
			order[j] = swap;
		}
		best_weight = target_weight;
		best = self->direction;
		for (i = 0; i < N_DIRECTIONS; i++) {
			d = order[i];
			if (weights[d] > best_weight && direction_clear(self, navigation, d)) {
				best_weight = weights[d];
				best = d;
			}
		}
		set_facing(self, best);
		set_target(self, navigation);
		return;
	}

	/* --- otherwise keep marching on --- */
	set_target(self, navigation);
}

/* MovingForward: straight at the target, a new seek on arrival */
static void
move_forward(
	LfMobileNpc *self,
	gfloat       delta
){
	gfloat feet[3];
	gfloat d[3];
	gfloat distance;
	gfloat step;

	lf_npc_get_position(self->npc, feet);
	d[0] = self->target_position[0] - feet[0];
	d[1] = self->target_position[1] - feet[1];
	d[2] = self->target_position[2] - feet[2];
	distance = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
	step = LF_NPC_MOBILE_SPEED * delta * (self->flee_time > 0.0f ? 2.0f : 1.0f);

	if (distance - step < ARRIVAL_DISTANCE) {
		/* arrived: stand on the tile, the target is now the current tile */
		lf_npc_set_position(self->npc, self->target_position);
		self->cell[0] = self->target[0];
		self->cell[1] = self->target[1];
		self->target[0] = -1;
		self->target[1] = -1;
		self->state = LF_MOBILE_NPC_STATE_SEEKING;
		self->move_count++;
		return;
	}
	feet[0] += d[0] / distance * step;
	feet[1] += d[1] / distance * step;
	feet[2] += d[2] / distance * step;
	lf_npc_set_position(self->npc, feet);
}

/*
 * lf_mobile_npc_update:
 * MobilePersonMotor.Update: stop in front of a still player (the manager
 * folds the other conditions into "stopping"), walk again when the
 * player moves on, then seek or move.  The occupied tile of a walker
 * that stops stays taken.
 */
void
lf_mobile_npc_update(
	LfMobileNpc      *self,
	LfCityNavigation *navigation,
	LfRandom         *random,
	gfloat            delta
){
	gboolean wants_to_stop;

	g_return_if_fail(LF_IS_MOBILE_NPC(self));
	g_return_if_fail(LF_IS_CITY_NAVIGATION(navigation));
	g_return_if_fail(LF_IS_RANDOM(random));

	if (lf_npc_is_dead(self->npc) || delta <= 0.0f)
		return;

	self->anim_time += delta;
	if (self->flee_time > 0.0f)
		self->flee_time = MAX(self->flee_time - delta, 0.0f);

	/* InitMotor's SetFacing(Random), on the first tick */
	if (self->direction < 0)
		set_facing(self, lf_random_range(random, 0, N_DIRECTIONS));

	/* --- idle in front of a still player --- */
	wants_to_stop = FALSE;
	if (self->have_player && self->stopping && self->flee_time <= 0.0f) {
		gfloat feet[3];
		gfloat dx;
		gfloat dz;

		lf_npc_get_position(self->npc, feet);
		dx = feet[0] - self->player[0];
		dz = feet[2] - self->player[2];
		wants_to_stop = dx * dx + dz * dz < LF_NPC_MOBILE_IDLE_DISTANCE * LF_NPC_MOBILE_IDLE_DISTANCE;
	}
	if (!wants_to_stop && self->idle) {
		self->idle = FALSE;
		self->state = self->target[0] >= 0 ? LF_MOBILE_NPC_STATE_MOVING
		                                   : LF_MOBILE_NPC_STATE_SEEKING;
		self->anim_time = 0.0f;
	} else if (wants_to_stop && !self->idle) {
		self->idle = TRUE;
		self->state = LF_MOBILE_NPC_STATE_IDLE;
		self->anim_time = 0.0f;
	}

	switch (self->state) {
	case LF_MOBILE_NPC_STATE_SEEKING:
		seek(self, navigation, random);
		break;
	case LF_MOBILE_NPC_STATE_MOVING:
		move_forward(self, delta);
		break;
	case LF_MOBILE_NPC_STATE_IDLE:
	default:
		break;
	}
}

/* --- private (lf-npc-private.h) --- */

void
lf_mobile_npc_set_surroundings(
	LfMobileNpc      *self,
	const gfloat     *player,
	gboolean          stopping,
	LfCollisionWorld *collision
){
	g_return_if_fail(LF_IS_MOBILE_NPC(self));
	g_return_if_fail(collision == NULL || LF_IS_COLLISION_WORLD(collision));

	self->have_player = player != NULL;
	if (player != NULL)
		memcpy(self->player, player, sizeof(self->player));
	self->stopping = stopping;
	if (self->collision != collision) {
		g_clear_object(&self->collision);
		if (collision != NULL)
			self->collision = (LfCollisionWorld *)g_object_ref(collision);
	}
}

LfMobileNpcState
lf_mobile_npc_get_state(LfMobileNpc *self)
{
	g_return_val_if_fail(LF_IS_MOBILE_NPC(self), LF_MOBILE_NPC_STATE_SEEKING);

	return self->state;
}

guint
lf_mobile_npc_get_seek_count(LfMobileNpc *self)
{
	g_return_val_if_fail(LF_IS_MOBILE_NPC(self), 0);

	return self->seek_count;
}

guint
lf_mobile_npc_get_move_count(LfMobileNpc *self)
{
	g_return_val_if_fail(LF_IS_MOBILE_NPC(self), 0);

	return self->move_count;
}

void
lf_mobile_npc_get_cell(
	LfMobileNpc *self,
	gint        *x,
	gint        *y
){
	g_return_if_fail(LF_IS_MOBILE_NPC(self));

	if (x != NULL)
		*x = self->cell[0];
	if (y != NULL)
		*y = self->cell[1];
}

void
lf_mobile_npc_get_target_cell(
	LfMobileNpc *self,
	gint        *x,
	gint        *y
){
	g_return_if_fail(LF_IS_MOBILE_NPC(self));

	if (x != NULL)
		*x = self->target[0];
	if (y != NULL)
		*y = self->target[1];
}

void
lf_mobile_npc_release(
	LfMobileNpc      *self,
	LfCityNavigation *navigation
){
	g_return_if_fail(LF_IS_MOBILE_NPC(self));
	g_return_if_fail(LF_IS_CITY_NAVIGATION(navigation));

	lf_city_navigation_set_occupied(navigation, self->cell[0], self->cell[1], FALSE);
	if (self->target[0] >= 0)
		lf_city_navigation_set_occupied(navigation, self->target[0], self->target[1], FALSE);
}

void
lf_mobile_npc_translate(
	LfMobileNpc  *self,
	const gfloat *offset
){
	g_return_if_fail(LF_IS_MOBILE_NPC(self));
	g_return_if_fail(offset != NULL);

	self->target_position[0] += offset[0];
	self->target_position[1] += offset[1];
	self->target_position[2] += offset[2];
	self->flee_from[0] += offset[0];
	self->flee_from[1] += offset[1];
	self->flee_from[2] += offset[2];
	self->player[0] += offset[0];
	self->player[1] += offset[1];
	self->player[2] += offset[2];
}

void
lf_mobile_npc_flee(
	LfMobileNpc  *self,
	const gfloat *from,
	gfloat        seconds
){
	g_return_if_fail(LF_IS_MOBILE_NPC(self));
	g_return_if_fail(from != NULL);

	memcpy(self->flee_from, from, sizeof(self->flee_from));
	self->flee_time = MAX(seconds, 0.0f);
	if (self->idle) {
		self->idle = FALSE;
		self->state = self->target[0] >= 0 ? LF_MOBILE_NPC_STATE_MOVING
		                                   : LF_MOBILE_NPC_STATE_SEEKING;
	}
}

gboolean
lf_mobile_npc_is_fleeing(LfMobileNpc *self)
{
	g_return_val_if_fail(LF_IS_MOBILE_NPC(self), FALSE);

	return self->flee_time > 0.0f;
}

gfloat
lf_mobile_npc_get_anim_time(LfMobileNpc *self)
{
	g_return_val_if_fail(LF_IS_MOBILE_NPC(self), 0.0f);

	return self->anim_time;
}
