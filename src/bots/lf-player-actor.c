/*
 * lf-player-actor.c - an actor that drives the session's own player
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M17 unit U17.2.  Walking is #LfAgent's point goal (issued again only
 * when the destination moved, so its path survives); fighting is the
 * agent's own way (close in, stand, face the chest, ready and swing),
 * with the aim error turning the look off the foe by a spread that
 * follows the golden angle from swing to swing (deterministic, no
 * random draw).
 */

#include "librefall.h"
#include "bots/lf-player-actor.h"

#include <math.h>
#include <string.h>

/* the agent's point goal is issued again when the point moved this far */
#define REISSUE_DISTANCE (0.75f)

/* swings start within this flat distance of the foe */
#define SWING_DISTANCE (LF_MELEE_REACH * 0.8f)

/* the golden angle in radians: an even spread of aim errors */
#define GOLDEN_ANGLE (2.39996323)

struct _LfPlayerActor {
	GObject    parent_instance;

	LfSession *session;      /* weak pointer */
	LfEntity  *engaged;      /* weak pointer */
	gfloat     aim_error;
	gboolean   walking;      /* our point goal runs on the agent */
	gfloat     walk_point[3];
	gfloat     walk_tolerance;
	guint      swings;
	gboolean   rested;       /* G2: the rest running is ours */
	guint      rests;
};

static void lf_player_actor_actor_init(LfActorInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE(LfPlayerActor, lf_player_actor, G_TYPE_OBJECT,
	G_IMPLEMENT_INTERFACE(LF_TYPE_ACTOR, lf_player_actor_actor_init))

static gfloat
flat_distance(
	const gfloat *a,
	const gfloat *b
){
	return sqrtf((a[0] - b[0]) * (a[0] - b[0]) + (a[2] - b[2]) * (a[2] - b[2]));
}

static LfAgent *
actor_agent(LfPlayerActor *self)
{
	return self->session != NULL ? lf_agent_ensure_for_session(self->session) : NULL;
}

/* ends our walk on the agent (only ours: a script's goal stays) */
static void
stop_walking(LfPlayerActor *self)
{
	LfAgent *agent;

	if (!self->walking)
		return;
	self->walking = FALSE;
	agent = actor_agent(self);
	if (agent != NULL && lf_agent_get_goal(agent) == LF_AGENT_GOAL_POINT && lf_agent_is_busy(agent))
		lf_agent_stop(agent);
}

/* --- LfActor --- */

static const gchar *
player_get_name(LfActor *actor)
{
	LfPlayerActor *self;

	self = LF_PLAYER_ACTOR(actor);
	return self->session != NULL ? lf_session_get_player_name(self->session) : NULL;
}

static LfEntity *
player_get_entity(LfActor *actor)
{
	LfPlayerActor *self;
	LfPlayer *player;

	self = LF_PLAYER_ACTOR(actor);
	player = self->session != NULL ? lf_session_get_player(self->session) : NULL;
	return player != NULL ? LF_ENTITY(player) : NULL;
}

static LfSession *
player_get_session(LfActor *actor)
{
	return LF_PLAYER_ACTOR(actor)->session;
}

static void
player_move_to(
	LfActor      *actor,
	const gfloat *point,
	gfloat        tolerance,
	gboolean      run
){
	g_autoptr(GError) error = NULL;
	LfPlayerActor *self;
	LfAgent *agent;
	gfloat feet[3];

	self = LF_PLAYER_ACTOR(actor);
	agent = actor_agent(self);
	if (agent == NULL)
		return;
	if (point == NULL || !isfinite(point[0]) || !isfinite(point[1]) || !isfinite(point[2])) {
		stop_walking(self);
		return;
	}
	lf_session_get_player_position(self->session, feet);
	if (flat_distance(feet, point) <= tolerance) {
		stop_walking(self);
		return;
	}
	/* the same goal still running: its path is kept */
	if (self->walking && lf_agent_is_busy(agent) && lf_agent_get_goal(agent) == LF_AGENT_GOAL_POINT &&
	    flat_distance(self->walk_point, point) <= REISSUE_DISTANCE)
		return;
	lf_agent_set_running(agent, run);
	if (!lf_agent_goto(agent, point, MAX(tolerance, 0.1f), &error)) {
		g_debug("player actor: no walk: %s", error->message);
		self->walking = FALSE;
		return;
	}
	memcpy(self->walk_point, point, sizeof(self->walk_point));
	self->walk_tolerance = tolerance;
	self->walking = TRUE;
}

static void
player_engage(
	LfActor  *actor,
	LfEntity *target,
	gfloat    aim_error
){
	LfPlayerActor *self;

	self = LF_PLAYER_ACTOR(actor);
	self->aim_error = aim_error;
	if (target != self->engaged)
		g_set_weak_pointer(&self->engaged, target);
}

static LfEntity *
player_get_engaged(LfActor *actor)
{
	LfPlayerActor *self;

	self = LF_PLAYER_ACTOR(actor);
	if (self->engaged != NULL && lf_entity_is_dead(self->engaged))
		g_clear_weak_pointer(&self->engaged);
	return self->engaged;
}

/* the look towards @point from the eye, turned by @error_yaw degrees */
static void
face(
	LfPlayerActor *self,
	const gfloat  *point,
	gdouble        error_yaw
){
	LfPlayerMotor *motor;
	gfloat eye[3];
	gdouble dx;
	gdouble dy;
	gdouble dz;

	motor = lf_session_get_player_motor(self->session);
	if (motor != NULL) {
		lf_player_motor_get_eye_position(motor, eye);
	} else {
		lf_session_get_player_position(self->session, eye);
		eye[1] += LF_PLAYER_MOTOR_STANDING_HEIGHT - LF_PLAYER_MOTOR_EYE_OFFSET;
	}
	dx = (gdouble)(point[0] - eye[0]);
	dy = (gdouble)(point[1] - eye[1]);
	dz = (gdouble)(point[2] - eye[2]);
	if (fabs(dx) + fabs(dz) < 1e-4)
		return;
	lf_session_set_player_look(self->session, (gfloat)(atan2(dx, dz) * 180.0 / G_PI + error_yaw),
	                           (gfloat)(atan2(dy, sqrt(dx * dx + dz * dz)) * 180.0 / G_PI));
}

/* the fight: in reach, stand, face the chest (with the aim error) and swing */
static void
player_tick(
	LfActor *actor,
	gdouble  delta
){
	static const LfSwingDirection directions[] = {
		LF_SWING_DIRECTION_DOWN, LF_SWING_DIRECTION_LEFT, LF_SWING_DIRECTION_RIGHT,
		LF_SWING_DIRECTION_DOWN_LEFT, LF_SWING_DIRECTION_DOWN_RIGHT, LF_SWING_DIRECTION_UP
	};
	LfPlayerActor *self;
	LfMelee *melee;
	LfEntity *foe;
	gfloat feet[3];
	gfloat chest[3];
	gdouble error_yaw;

	(void)delta;
	self = LF_PLAYER_ACTOR(actor);
	foe = player_get_engaged(actor);
	if (self->session == NULL || foe == NULL || lf_session_is_player_dead(self->session))
		return;
	melee = lf_session_get_melee(self->session);
	if (melee == NULL)
		return;
	lf_session_get_player_position(self->session, feet);
	lf_entity_get_position(foe, chest);
	if (flat_distance(feet, chest) > SWING_DISTANCE)
		return;
	stop_walking(self);
	lf_session_set_player_input(self->session, NULL);
	chest[1] += 0.9f;
	error_yaw = (gdouble)self->aim_error * sin((gdouble)self->swings * GOLDEN_ANGLE);
	face(self, chest, error_yaw);
	if (!lf_melee_is_ready(melee))
		lf_melee_toggle_ready(melee);
	if (!lf_melee_is_swinging(melee) &&
	    lf_melee_attack(melee, directions[self->swings % G_N_ELEMENTS(directions)]))
		self->swings++;
}

static gboolean
player_take(
	LfActor     *actor,
	LfContainer *container,
	LfItem      *item
){
	LfPlayerActor *self;
	LfLootSystem *loot;

	self = LF_PLAYER_ACTOR(actor);
	loot = self->session != NULL ? lf_session_get_loot(self->session) : NULL;
	return loot != NULL && lf_loot_system_take(loot, container, item);
}

/*
 * player_set_resting:
 * G2: a brain that rests the player (hurt, nothing near) starts the
 * session's rest until healed (Daggerfall's rules decide: no rest with
 * foes near, in a town's streets and so on: refused, it walks on); told
 * to stop, a rest it started is cancelled.
 */
static void
player_set_resting(
	LfActor  *actor,
	gboolean  resting
){
	LfPlayerActor *self;
	LfRest *rest;

	self = LF_PLAYER_ACTOR(actor);
	rest = self->session != NULL ? lf_session_get_rest(self->session) : NULL;
	if (rest == NULL)
		return;
	if (resting && !lf_rest_is_resting(rest)) {
		g_autoptr(GError) error = NULL;

		stop_walking(self);
		self->rested = lf_rest_start(rest, self->session, LF_REST_MODE_UNTIL_HEALED, 0, &error);
		if (self->rested)
			self->rests++;
		else
			g_debug("player actor: no rest: %s", error->message);
	} else if (!resting && self->rested && lf_rest_is_resting(rest)) {
		lf_rest_cancel(rest);
		self->rested = FALSE;
	} else if (!lf_rest_is_resting(rest)) {
		self->rested = FALSE;
	}
}

guint
lf_player_actor_get_rests(LfPlayerActor *self)
{
	g_return_val_if_fail(LF_IS_PLAYER_ACTOR(self), 0);

	return self->rests;
}

static void
lf_player_actor_actor_init(LfActorInterface *iface)
{
	iface->get_name = player_get_name;
	iface->get_entity = player_get_entity;
	iface->get_session = player_get_session;
	iface->move_to = player_move_to;
	iface->engage = player_engage;
	iface->get_engaged = player_get_engaged;
	iface->tick = player_tick;
	iface->take = player_take;
	iface->set_resting = player_set_resting;
}

/* --- GObject --- */

static void
lf_player_actor_dispose(GObject *object)
{
	LfPlayerActor *self;

	self = LF_PLAYER_ACTOR(object);
	stop_walking(self);
	g_clear_weak_pointer(&self->engaged);
	if (self->session != NULL)
		g_object_remove_weak_pointer(G_OBJECT(self->session), (gpointer *)&self->session);
	self->session = NULL;
	G_OBJECT_CLASS(lf_player_actor_parent_class)->dispose(object);
}

static void
lf_player_actor_class_init(LfPlayerActorClass *klass)
{
	G_OBJECT_CLASS(klass)->dispose = lf_player_actor_dispose;
}

static void
lf_player_actor_init(LfPlayerActor *self)
{
	(void)self;
}

LfPlayerActor *
lf_player_actor_new(LfSession *session)
{
	LfPlayerActor *self;

	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	self = (LfPlayerActor *)g_object_new(LF_TYPE_PLAYER_ACTOR, NULL);
	self->session = session;
	g_object_add_weak_pointer(G_OBJECT(session), (gpointer *)&self->session);
	return self;
}

guint
lf_player_actor_get_swings(LfPlayerActor *self)
{
	g_return_val_if_fail(LF_IS_PLAYER_ACTOR(self), 0);

	return self->swings;
}
