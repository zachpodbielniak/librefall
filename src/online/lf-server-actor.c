/*
 * lf-server-actor.c - the server's bodies as bot actors
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M17 unit U17.3.  A driven actor turns the brain's intents into what a
 * client would do, checked by the same code:
 *
 *   move_to   the motor walks (or runs) the body straight to the point
 *             at a bot's speed (the server has no room geometry; its
 *             foes walk straight too) and moves the authoritative body
 *             with lf_server_place_bot()
 *   engage    in the realm's melee reach, a blow every attack-interval:
 *             the difficulty's aim error wastes a share of them (never
 *             sent), the rest are world-action "attack" requests
 *   take      world-action "take" of the pile's item (0: the gold)
 *   taunt     world-action "taunt"; heal: world-action "heal"
 *   rest      world-action "rest" / "stop-rest" (the realm's rest heals
 *             health and spell points in real time)
 *
 * The world answers a bot like a client: its refusals reach the bot's
 * messages (#LfServer::bot-message), and #LfServerBots counts them here.
 */

#include "librefall.h"
#include "online/lf-server-world-private.h"
#include "online/lf-server-bots-private.h"

#include <math.h>
#include <string.h>

G_DEFINE_ENUM_TYPE(LfServerBodyKind, lf_server_body_kind,
	G_DEFINE_ENUM_VALUE(LF_SERVER_BODY_PLAYER, "player"),
	G_DEFINE_ENUM_VALUE(LF_SERVER_BODY_FOE, "foe"))

/* ------------------------------------------------------------------ */
/* LfServerBody                                                       */

struct _LfServerBody {
	LfEntity          parent_instance;

	LfServerBodyKind  kind;
	guint64           entity_id;
	gchar            *account;
	LfEntity         *target;      /* weak pointer */
};

G_DEFINE_FINAL_TYPE(LfServerBody, lf_server_body, LF_TYPE_ENTITY)

static gint live_bodies;

static void
lf_server_body_finalize(GObject *object)
{
	LfServerBody *self;

	self = LF_SERVER_BODY(object);
	if (self->target != NULL)
		g_object_remove_weak_pointer(G_OBJECT(self->target), (gpointer *)&self->target);
	g_free(self->account);
	g_atomic_int_add(&live_bodies, -1);
	G_OBJECT_CLASS(lf_server_body_parent_class)->finalize(object);
}

static void
lf_server_body_class_init(LfServerBodyClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_server_body_finalize;
}

static void
lf_server_body_init(LfServerBody *self)
{
	(void)self;
	g_atomic_int_inc(&live_bodies);
}

LfServerBody *
lf_server_body_new(
	LfServerBodyKind  kind,
	guint64           entity_id,
	const gchar      *name
){
	LfServerBody *self;

	self = (LfServerBody *)g_object_new(LF_TYPE_SERVER_BODY, "kind",
	                                    kind == LF_SERVER_BODY_PLAYER ? LF_ENTITY_KIND_PLAYER
	                                                                  : LF_ENTITY_KIND_MONSTER,
	                                    NULL);
	self->kind = kind;
	self->entity_id = entity_id;
	lf_entity_set_load_id(LF_ENTITY(self), entity_id);
	lf_entity_set_name(LF_ENTITY(self), name != NULL ? name : "");
	lf_entity_set_team(LF_ENTITY(self), kind == LF_SERVER_BODY_PLAYER ? LF_MOBILE_TEAM_PLAYER_ALLY
	                                                                   : LF_MOBILE_TEAM_PLAYER_ENEMY);
	/* a mirror is never part of a save */
	lf_entity_set_saved(LF_ENTITY(self), FALSE);
	return self;
}

LfServerBodyKind
lf_server_body_get_body_kind(LfServerBody *self)
{
	g_return_val_if_fail(LF_IS_SERVER_BODY(self), LF_SERVER_BODY_FOE);
	return self->kind;
}

guint64
lf_server_body_get_entity_id(LfServerBody *self)
{
	g_return_val_if_fail(LF_IS_SERVER_BODY(self), 0);
	return self->entity_id;
}

void
lf_server_body_set_entity_id(
	LfServerBody *self,
	guint64       entity_id
){
	g_return_if_fail(LF_IS_SERVER_BODY(self));

	self->entity_id = entity_id;
	lf_entity_set_load_id(LF_ENTITY(self), entity_id);
}

const gchar *
lf_server_body_get_account(LfServerBody *self)
{
	g_return_val_if_fail(LF_IS_SERVER_BODY(self), NULL);
	return self->account;
}

void
lf_server_body_set_account(
	LfServerBody *self,
	const gchar  *account
){
	g_return_if_fail(LF_IS_SERVER_BODY(self));

	if (g_strcmp0(self->account, account) == 0)
		return;
	g_free(self->account);
	self->account = g_strdup(account);
}

LfEntity *
lf_server_body_get_target(LfServerBody *self)
{
	g_return_val_if_fail(LF_IS_SERVER_BODY(self), NULL);
	return self->target;
}

void
lf_server_body_set_target(
	LfServerBody *self,
	LfEntity     *target
){
	g_return_if_fail(LF_IS_SERVER_BODY(self));
	g_return_if_fail(target == NULL || LF_IS_ENTITY(target));

	if (self->target == target)
		return;
	if (self->target != NULL)
		g_object_remove_weak_pointer(G_OBJECT(self->target), (gpointer *)&self->target);
	self->target = target;
	if (target != NULL)
		g_object_add_weak_pointer(G_OBJECT(target), (gpointer *)&self->target);
}

guint
lf_server_body_get_live_count(void)
{
	return (guint)g_atomic_int_get(&live_bodies);
}

/* ------------------------------------------------------------------ */
/* LfServerActor                                                      */

struct _LfServerActor {
	GObject        parent_instance;

	LfServer      *server;      /* weak pointer */
	gchar         *account;
	LfServerBody  *body;
	gboolean       driven;

	/* the intents */
	gboolean       has_destination;
	gdouble        destination[3];
	gdouble        tolerance;
	gboolean       run;
	LfServerBody  *engaged;     /* referenced */
	gfloat         aim_error;
	GRand         *rand;
	gint64         next_swing_us;

	/* counters */
	guint          swings;
	guint          whiffs;
	guint          refusals;
	gchar         *last_refusal;

	/* U17.5: fighting at range, walking on the room's walk mesh */
	gboolean       bow;
	gchar         *spell;
	guint          reserve;
	gint64         next_shot_us;
	gint64         next_cast_us;
	guint          shots;
	guint          casts;
	gfloat        *path;
	guint          path_n;
	guint          path_i;
	gdouble        path_goal[3];
	gint64         path_at_us;
	gboolean       path_failed;
	guint          paths;
	gint64         next_door_us;
};

static void lf_server_actor_actor_init(LfActorInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE(LfServerActor, lf_server_actor, G_TYPE_OBJECT,
	G_IMPLEMENT_INTERFACE(LF_TYPE_ACTOR, lf_server_actor_actor_init))

/* the world of the actor's server, NULL once the server is gone */
static LfServerWorld *
actor_world(LfServerActor *self)
{
	return self->server != NULL ? lf_server_get_world(self->server) : NULL;
}

/*
 * request:
 * One world action as the bot, through the same entry a client's
 * message takes.  Returns TRUE when the world did not refuse it (a
 * refusal reaches the bot's messages at once: the world answers on the
 * same thread before handle() returns).
 */
static gboolean
request(
	LfServerActor *self,
	LfWorldAction  action,
	guint64        target,
	const gchar   *text,
	guint32        number
){
	g_autoptr(GVariant) payload = NULL;
	LfServerWorld *world;
	guint before;

	world = actor_world(self);
	if (world == NULL || !self->driven)
		return FALSE;
	/* the gaps batch 2 integration: the realm's own word on the bot's
	 * death, not the mirror's (synced at the start of the bots' tick): a
	 * bot slain since in the same tick (another's spell, a burning foe)
	 * asks nothing the realm would refuse as "you are dead" */
	{
		LfServerVitals vitals;

		if (action != LF_WORLD_ACTION_CHARACTER && action != LF_WORLD_ACTION_INSPECT &&
		    lf_server_world_get_vitals(world, self->account, &vitals) && vitals.dead)
			return FALSE;
	}
	payload = g_variant_ref_sink(g_variant_new("(ytsu)", (guint8)action, target,
	                                           text != NULL ? text : "", number));
	before = self->refusals;
	lf_server_bots_count_request(lf_server_get_bots(self->server));
	lf_server_world_handle(world, self->account, LF_ONLINE_OPCODE_WORLD_ACTION, payload);
	return self->refusals == before;
}

/* the bot's body moves on the server and in the mirror at once */
static void
move_body(
	LfServerActor *self,
	const gdouble *at,
	gdouble        yaw
){
	gfloat feet[3];

	if (!lf_server_place_bot(self->server, self->account, NULL, at[0], at[1], at[2], yaw, NULL))
		return;
	feet[0] = (gfloat)at[0];
	feet[1] = (gfloat)at[1];
	feet[2] = (gfloat)at[2];
	lf_entity_set_position(LF_ENTITY(self->body), feet);
	lf_entity_set_yaw(LF_ENTITY(self->body), (gfloat)fmod(yaw, 360.0));
}

/* flat distance of two room points */
static gdouble
flat(
	const gdouble *a,
	const gdouble *b
){
	return sqrt((a[0] - b[0]) * (a[0] - b[0]) + (a[2] - b[2]) * (a[2] - b[2]));
}

/* how far a walk goal is: flat, unless it lies on another storey (U17.5:
 * the room's walk mesh takes a bot up and down stairs) */
static gdouble
walk_distance(
	const gdouble *a,
	const gdouble *b
){
	gdouble dy;

	dy = fabs(a[1] - b[1]);
	return flat(a, b) + (dy > 2.0 ? dy : 0.0);
}

/* --- LfActor: names and bodies --- */

static const gchar *
actor_get_name(LfActor *actor)
{
	return lf_entity_get_name(LF_ENTITY(LF_SERVER_ACTOR(actor)->body));
}

static LfEntity *
actor_get_entity(LfActor *actor)
{
	return LF_ENTITY(LF_SERVER_ACTOR(actor)->body);
}

static LfSession *
actor_get_session(LfActor *actor)
{
	/* the server runs no session for its rooms */
	(void)actor;
	return NULL;
}

/* --- LfActor: intents --- */

static void
actor_move_to(
	LfActor      *actor,
	const gfloat *point,
	gfloat        tolerance,
	gboolean      run
){
	LfServerActor *self;

	self = LF_SERVER_ACTOR(actor);
	if (point == NULL) {
		self->has_destination = FALSE;
		return;
	}
	self->has_destination = TRUE;
	self->destination[0] = point[0];
	self->destination[1] = point[1];
	self->destination[2] = point[2];
	self->tolerance = MAX(tolerance, 0.05f);
	self->run = run;
}

static void
actor_engage(
	LfActor  *actor,
	LfEntity *target,
	gfloat    aim_error
){
	LfServerActor *self;

	self = LF_SERVER_ACTOR(actor);
	self->aim_error = aim_error;
	if (target != NULL && !LF_IS_SERVER_BODY(target))
		target = NULL;
	if ((LfEntity *)self->engaged == target)
		return;
	g_clear_object(&self->engaged);
	if (target != NULL)
		self->engaged = (LfServerBody *)g_object_ref(target);
}

static LfEntity *
actor_get_engaged(LfActor *actor)
{
	LfServerActor *self;

	self = LF_SERVER_ACTOR(actor);
	return self->engaged != NULL ? LF_ENTITY(self->engaged) : NULL;
}

/* --- U17.5: paths, doors and ranged fighting --- */

static void
clear_path(LfServerActor *self)
{
	g_clear_pointer(&self->path, g_free);
	self->path_n = 0;
	self->path_i = 0;
}

/*
 * next_point:
 * Where the bot walks next on its way to its destination: the
 * destination itself when the room has no walk mesh or the straight
 * walk stays on it, else the next point of a path (asked again when the
 * destination moved a metre or after two seconds).  FALSE when there is
 * no way (it stands).
 */
static gboolean
next_point(
	LfServerActor *self,
	LfServerWorld *world,
	const gdouble *at,
	gdouble       *out
){
	const gchar *room;
	gboolean has_level;
	gint64 now;
	gdouble moved;

	room = lf_server_get_player_room(self->server, self->account);
	if (lf_server_world_can_walk(world, room, at, self->destination)) {
		clear_path(self);
		memcpy(out, self->destination, sizeof(gdouble) * 3);
		return TRUE;
	}
	now = lf_server_world_now_us(world);
	moved = sqrt((self->destination[0] - self->path_goal[0]) * (self->destination[0] - self->path_goal[0]) +
	             (self->destination[2] - self->path_goal[2]) * (self->destination[2] - self->path_goal[2]));
	/* no way there at the last ask: it waits a second before asking again */
	if (self->path == NULL && self->path_failed && moved <= 1.0 && now - self->path_at_us < G_USEC_PER_SEC)
		return FALSE;
	if (self->path == NULL || self->path_i >= self->path_n ||
	    (moved > 1.0 && now - self->path_at_us > 500 * 1000) || now - self->path_at_us > 2 * G_USEC_PER_SEC) {
		clear_path(self);
		self->path = lf_server_world_find_path(world, room, at, self->destination, &self->path_n,
		                                       &has_level);
		memcpy(self->path_goal, self->destination, sizeof(self->path_goal));
		self->path_at_us = now;
		self->path_failed = self->path == NULL && has_level;
		if (self->path == NULL) {
			if (has_level)
				return FALSE;
			memcpy(out, self->destination, sizeof(gdouble) * 3);
			return TRUE;
		}
		self->paths++;
		self->path_i = 1;
	}
	/* the points it already stands on are done */
	while (self->path_i < self->path_n) {
		gdouble point[3];

		point[0] = self->path[self->path_i * 3];
		point[1] = self->path[self->path_i * 3 + 1];
		point[2] = self->path[self->path_i * 3 + 2];
		/* the gaps unit (G2): a ladder's top over its foot is not reached
		 * until climbed */
		if (flat(at, point) >= 0.15 || fabs(at[1] - point[1]) > 1.0)
			break;
		self->path_i++;
	}
	if (self->path_i >= self->path_n) {
		memcpy(out, self->destination, sizeof(gdouble) * 3);
		return TRUE;
	}
	out[0] = self->path[self->path_i * 3];
	out[1] = self->path[self->path_i * 3 + 1];
	out[2] = self->path[self->path_i * 3 + 2];
	return TRUE;
}

/* a closed door on the next leg within reach: it is opened (used, or
 * picked and bashed when locked) before the bot walks on; TRUE while
 * the bot waits at it */
static gboolean
open_door_on_way(
	LfServerActor *self,
	LfServerWorld *world,
	const gdouble *at,
	const gdouble *next
){
	gboolean locked;
	guint64 door;
	gint64 now;

	door = lf_server_world_door_on_way(world, lf_server_get_player_room(self->server, self->account),
	                                   at, next, &locked);
	if (door == 0)
		return FALSE;
	now = lf_server_world_now_us(world);
	if (now < self->next_door_us)
		return TRUE;
	self->next_door_us = now + G_USEC_PER_SEC / 2;
	if (!locked)
		request(self, LF_WORLD_ACTION_USE, door, NULL, 0);
	else
		lf_server_actor_open_door(self, door);
	/* refused (too far): walk on to it */
	return !(g_strcmp0(self->last_refusal, "too far away") == 0);
}

/*
 * shoot_or_cast:
 * A bot with a bow and arrows, or a spell and the spell points beyond its
 * reserve, takes its turn at range: the engaged foe within shoot-range
 * or spell-range and in sight.  TRUE when it stood to shoot or cast
 * (whether the world accepted it or not).
 */
static gboolean
shoot_or_cast(
	LfServerActor *self,
	LfServerWorld *world,
	const gdouble *at
){
	LfServerConfig *config;
	LfServerVitals vitals;
	const gchar *room;
	gfloat there[3];
	gdouble foe[3];
	gdouble d;
	gint64 now;
	guint64 target;

	if (!self->bow && self->spell == NULL)
		return FALSE;
	config = lf_server_get_config(self->server);
	room = lf_server_get_player_room(self->server, self->account);
	lf_entity_get_position(LF_ENTITY(self->engaged), there);
	foe[0] = there[0];
	foe[1] = there[1];
	foe[2] = there[2];
	d = sqrt((foe[0] - at[0]) * (foe[0] - at[0]) + (foe[1] - at[1]) * (foe[1] - at[1]) +
	         (foe[2] - at[2]) * (foe[2] - at[2]));
	if (d <= lf_server_config_get_melee_reach(config) * 0.95 || !lf_server_world_sees(world, room, at, foe))
		return FALSE;
	now = lf_server_world_now_us(world);
	target = lf_server_body_get_entity_id(self->engaged);
	if (self->bow && d <= lf_server_config_get_shoot_range(config) &&
	    lf_server_world_count_arrows(world, self->account) > 0) {
		if (now >= self->next_shot_us) {
			/* the classic bow cooldown at Speed 50 is 1.33 s */
			self->next_shot_us = now + (gint64)(1.5 * G_USEC_PER_SEC);
			if (request(self, LF_WORLD_ACTION_SHOOT, target, NULL, 0))
				self->shots++;
			/* counted from the realm's stamp, as the blows (actor_tick()) */
			self->next_shot_us = lf_server_world_now_us(world) + (gint64)(1.5 * G_USEC_PER_SEC);
		}
		move_body(self, at, atan2(foe[0] - at[0], foe[2] - at[2]) * 180.0 / G_PI);
		return TRUE;
	}
	if (self->spell != NULL && d <= lf_server_config_get_spell_range(config) &&
	    lf_server_world_get_vitals(world, self->account, &vitals)) {
		gint cost;

		cost = lf_server_world_spell_cost(world, self->account, self->spell);
		if (cost >= 0 && (gint)vitals.magicka >= cost + (gint)self->reserve) {
			if (now >= self->next_cast_us) {
				self->next_cast_us = now + 2 * G_USEC_PER_SEC;
				if (request(self, LF_WORLD_ACTION_CAST, target, self->spell, 0))
					self->casts++;
				self->next_cast_us = lf_server_world_now_us(world) + 2 * G_USEC_PER_SEC;
			}
			move_body(self, at, atan2(foe[0] - at[0], foe[2] - at[2]) * 180.0 / G_PI);
			return TRUE;
		}
	}
	return FALSE;
}

/*
 * actor_tick:
 * The motor of a driven actor: the walk, then a blow when the foe is in
 * reach and the realm's attack interval passed (the world's own clock,
 * so a blow is never refused as "too fast").
 */
static void
actor_tick(
	LfActor *actor,
	gdouble  delta
){
	LfServerActor *self;
	LfServerWorld *world;
	gdouble at[3];
	gdouble yaw;
	gint64 now;

	self = LF_SERVER_ACTOR(actor);
	world = actor_world(self);
	if (!self->driven || world == NULL || !isfinite(delta) || delta <= 0.0 ||
	    lf_entity_is_dead(LF_ENTITY(self->body)) ||
	    !lf_server_get_player_position(self->server, self->account, at))
		return;
	lf_server_get_player_yaw(self->server, self->account, &yaw);

	/* --- at range: a bow or a spell instead of walking in (U17.5) --- */
	if (self->engaged != NULL && !lf_entity_is_dead(LF_ENTITY(self->engaged)) &&
	    shoot_or_cast(self, world, at)) {
		self->has_destination = FALSE;
		return;
	}

	/* --- the walk: straight, or along the room's walk mesh (U17.5) --- */
	if (self->has_destination) {
		gdouble d;

		d = walk_distance(at, self->destination);
		if (d > self->tolerance) {
			gdouble speed;
			gdouble step;
			gdouble next[3];
			guint i;

			speed = self->run ? LF_SERVER_ACTOR_RUN_SPEED : LF_SERVER_ACTOR_WALK_SPEED;
			speed = MIN(speed, lf_server_config_get_max_speed(lf_server_get_config(self->server)));
			step = MIN(speed * delta, d - self->tolerance * 0.5);
			if (next_point(self, world, at, next) && !open_door_on_way(self, world, at, next)) {
				gdouble leg;

				leg = sqrt((next[0] - at[0]) * (next[0] - at[0]) + (next[1] - at[1]) * (next[1] - at[1]) +
				           (next[2] - at[2]) * (next[2] - at[2]));
				if (leg > 1e-6) {
					gdouble from[3];

					/* the gaps unit (G2): ladders and water are slower; a
					 * ladder's leg runs from the path's previous point */
					memcpy(from, at, sizeof(from));
					if (self->path != NULL && self->path_i > 0 && self->path_i < self->path_n) {
						from[0] = self->path[(self->path_i - 1) * 3];
						from[1] = self->path[(self->path_i - 1) * 3 + 1];
						from[2] = self->path[(self->path_i - 1) * 3 + 2];
					}
					step *= lf_server_world_leg_factor(world,
					                                   lf_server_get_player_room(self->server,
					                                                             self->account),
					                                   from, next);
					step = MIN(step, leg);
					if (fabs(next[0] - at[0]) > 1e-6 || fabs(next[2] - at[2]) > 1e-6)
						yaw = atan2(next[0] - at[0], next[2] - at[2]) * 180.0 / G_PI;
					for (i = 0; i < 3; i++)
						at[i] += (next[i] - at[i]) * step / leg;
					move_body(self, at, yaw);
				}
			}
		}
	}

	/* --- the blow --- */
	if (self->engaged == NULL || lf_entity_is_dead(LF_ENTITY(self->engaged)))
		return;
	{
		gfloat there[3];
		gdouble foe[3];

		lf_entity_get_position(LF_ENTITY(self->engaged), there);
		foe[0] = there[0];
		foe[1] = there[1];
		foe[2] = there[2];
		if (sqrt((foe[0] - at[0]) * (foe[0] - at[0]) + (foe[1] - at[1]) * (foe[1] - at[1]) +
		         (foe[2] - at[2]) * (foe[2] - at[2])) >
		    lf_server_config_get_melee_reach(lf_server_get_config(self->server)) * 0.95)
			return;
		now = lf_server_world_now_us(world);
		if (now < self->next_swing_us)
			return;
		self->next_swing_us = now + (gint64)(lf_server_config_get_attack_interval(
		                                         lf_server_get_config(self->server)) * G_USEC_PER_SEC) + 1;
		/* face the foe */
		yaw = atan2(foe[0] - at[0], foe[2] - at[2]) * 180.0 / G_PI;
		move_body(self, at, yaw);
		/* the difficulty's aim: a share of the blows goes wide */
		if (g_rand_double(self->rand) * 90.0 < (gdouble)self->aim_error) {
			self->whiffs++;
			return;
		}
		self->swings++;
		request(self, LF_WORLD_ACTION_ATTACK, lf_server_body_get_entity_id(self->engaged), NULL, 0);
		/* the gaps batch 2 integration: the interval counts from when the
		 * realm stamped the blow (the request is handled at once, but the
		 * clock may move on between the read above and the stamp when the
		 * host is busy: counted from the read, the next blow came a hair
		 * too soon and was refused as "too fast") */
		self->next_swing_us = lf_server_world_now_us(world) + (gint64)(lf_server_config_get_attack_interval(
		                          lf_server_get_config(self->server)) * G_USEC_PER_SEC) + 1;
		/* the foe's health (and whom it fights) in the mirror at once */
		lf_server_bots_refresh_foe(lf_server_get_bots(self->server),
		                           lf_server_get_player_room(self->server, self->account),
		                           lf_server_body_get_entity_id(self->engaged));
	}
}

static gboolean
actor_take(
	LfActor     *actor,
	LfContainer *container,
	LfItem      *item
){
	/* the server has no session containers: piles go through take_from_pile */
	(void)actor;
	(void)container;
	(void)item;
	return FALSE;
}

static void
actor_say(
	LfActor     *actor,
	const gchar *line
){
	LfServerActor *self;

	self = LF_SERVER_ACTOR(actor);
	if (self->server != NULL)
		lf_server_bots_say(lf_server_get_bots(self->server), self->account,
		                   lf_entity_get_name(LF_ENTITY(self->body)), line);
}

static gboolean
actor_closes_in(LfActor *actor)
{
	/* the brain walks it to the foe (move_to) */
	(void)actor;
	return FALSE;
}

/* --- LfActor: senses --- */

static GPtrArray *
actor_list_bodies(LfActor *actor)
{
	LfServerActor *self;
	GPtrArray *bodies;
	const gchar *room;
	gdouble at[3];
	guint i;

	self = LF_SERVER_ACTOR(actor);
	if (self->server == NULL)
		return g_ptr_array_new();
	room = lf_server_get_player_room(self->server, self->account);
	bodies = lf_server_bots_list_bodies(lf_server_get_bots(self->server), room);
	/* U17.5: a bot perceives the foes it sees, and those already fighting
	 * (the party's noise); a foe behind a wall that fights nobody is not
	 * there for it */
	if (!lf_server_get_player_position(self->server, self->account, at))
		return bodies;
	for (i = 0; i < bodies->len;) {
		LfServerBody *body;
		gfloat there[3];
		gdouble foe[3];

		body = LF_SERVER_BODY(g_ptr_array_index(bodies, i));
		if (lf_server_body_get_body_kind(body) == LF_SERVER_BODY_FOE &&
		    lf_server_body_get_target(body) == NULL) {
			lf_entity_get_position(LF_ENTITY(body), there);
			foe[0] = there[0];
			foe[1] = there[1];
			foe[2] = there[2];
			if (!lf_server_world_sees(actor_world(self), room, at, foe)) {
				g_ptr_array_remove_index_fast(bodies, i);
				continue;
			}
		}
		i++;
	}
	return bodies;
}

static gboolean
actor_is_hostile(
	LfActor  *actor,
	LfEntity *body
){
	LfServerActor *self;
	LfServerBody *other;

	self = LF_SERVER_ACTOR(actor);
	if (!LF_IS_SERVER_BODY(body))
		return FALSE;
	other = LF_SERVER_BODY(body);
	if (other->kind == LF_SERVER_BODY_FOE)
		return TRUE;
	/* U19.2: a player is hostile when PvP says so (a duel, the other side
	 * of a match, the wild zone) */
	return self->server != NULL && other->account != NULL &&
	       lf_server_pvp_are_enemies(lf_server_get_pvp(self->server), self->account, other->account);
}

static LfEntity *
actor_get_foe_target(
	LfActor  *actor,
	LfEntity *foe
){
	(void)actor;
	return LF_IS_SERVER_BODY(foe) ? LF_SERVER_BODY(foe)->target : NULL;
}

static GPtrArray *
actor_list_piles(LfActor *actor)
{
	LfServerActor *self;

	self = LF_SERVER_ACTOR(actor);
	if (self->server == NULL)
		return g_ptr_array_new_with_free_func((GDestroyNotify)lf_bot_pile_unref);
	return lf_server_bots_list_piles(lf_server_get_bots(self->server),
	                                 lf_server_get_player_room(self->server, self->account));
}

static gboolean
actor_take_from_pile(
	LfActor   *actor,
	LfBotPile *pile,
	guint64    item_id
){
	LfServerActor *self;
	gboolean taken;

	self = LF_SERVER_ACTOR(actor);
	taken = request(self, LF_WORLD_ACTION_TAKE, lf_bot_pile_get_id(pile), NULL, (guint32)item_id);
	/* the pile changed: the room's piles are read again */
	if (self->server != NULL)
		lf_server_bots_forget_piles(lf_server_get_bots(self->server),
		                            lf_server_get_player_room(self->server, self->account));
	return taken;
}

/* --- LfActor: the realm's taunt, heal and rest --- */

static gboolean
actor_taunt(
	LfActor  *actor,
	LfEntity *foe
){
	LfServerActor *self;
	const gchar *room;

	self = LF_SERVER_ACTOR(actor);
	if (!LF_IS_SERVER_BODY(foe) || LF_SERVER_BODY(foe)->kind != LF_SERVER_BODY_FOE || self->server == NULL)
		return FALSE;
	/* the realm's taunt reaches as far as a foe senses (the brain senses
	 * further): out of it the tank closes in first */
	{
		gfloat a[3];
		gfloat b[3];
		gdouble d;

		lf_entity_get_position(LF_ENTITY(self->body), a);
		lf_entity_get_position(foe, b);
		d = sqrt((gdouble)((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) +
		                   (a[2] - b[2]) * (a[2] - b[2])));
		if (d > lf_server_config_get_foe_aggro_radius(lf_server_get_config(self->server)) * 0.95)
			return FALSE;
	}
	if (!request(self, LF_WORLD_ACTION_TAUNT, LF_SERVER_BODY(foe)->entity_id, NULL, 0))
		return FALSE;
	room = lf_server_get_player_room(self->server, self->account);
	/* the mirror learns at once whom the foe fights now */
	if (g_strcmp0(lf_server_world_get_foe_target(actor_world(self), room,
	                                             LF_SERVER_BODY(foe)->entity_id),
	              self->account) != 0)
		return FALSE;
	lf_server_body_set_target(LF_SERVER_BODY(foe), LF_ENTITY(self->body));
	return TRUE;
}

static gint
actor_get_heal_cost(LfActor *actor)
{
	(void)actor;
	return LF_SERVER_WORLD_HEAL_COST;
}

static gint
actor_cast_heal(
	LfActor   *actor,
	LfEntity  *target,
	GError   **error
){
	LfServerActor *self;
	LfServerVitals before;
	LfServerVitals after;
	const gchar *patient;

	self = LF_SERVER_ACTOR(actor);
	patient = LF_IS_SERVER_BODY(target) ? LF_SERVER_BODY(target)->account : NULL;
	if (patient == NULL || actor_world(self) == NULL ||
	    !lf_server_world_get_vitals(actor_world(self), patient, &before)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "nobody to heal");
		return -1;
	}
	if (!request(self, LF_WORLD_ACTION_HEAL, 0, patient, 0)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "%s",
		            self->last_refusal != NULL ? self->last_refusal : "refused");
		return -1;
	}
	lf_server_world_get_vitals(actor_world(self), patient, &after);
	/* the mirror learns the new health at once (the brain reads it) */
	lf_entity_set_health(target, (gint)after.health);
	if (patient != NULL && g_strcmp0(patient, self->account) != 0) {
		LfServerVitals own;

		if (lf_server_world_get_vitals(actor_world(self), self->account, &own))
			lf_entity_set_magicka(LF_ENTITY(self->body), (gint)own.magicka);
	} else {
		lf_entity_set_magicka(LF_ENTITY(self->body), (gint)after.magicka);
	}
	return (gint)(after.health - MIN(before.health, after.health));
}

static void
actor_set_resting(
	LfActor  *actor,
	gboolean  resting
){
	LfServerActor *self;

	self = LF_SERVER_ACTOR(actor);
	/* the realm lets nobody rest while a foe fights them, wherever it is
	 * (the brain only looks around): the bot waits it out standing */
	if (resting) {
		g_autoptr(GPtrArray) bodies = NULL;
		guint i;

		bodies = actor_list_bodies(actor);
		for (i = 0; i < bodies->len; i++) {
			LfServerBody *body;

			body = LF_SERVER_BODY(g_ptr_array_index(bodies, i));
			if (body->kind == LF_SERVER_BODY_FOE && !lf_entity_is_dead(LF_ENTITY(body)) &&
			    body->target == LF_ENTITY(self->body))
				return;
		}
	}
	request(self, resting ? LF_WORLD_ACTION_REST : LF_WORLD_ACTION_STOP_REST, 0, NULL, 0);
}

static void
lf_server_actor_actor_init(LfActorInterface *iface)
{
	iface->get_name = actor_get_name;
	iface->get_entity = actor_get_entity;
	iface->get_session = actor_get_session;
	iface->move_to = actor_move_to;
	iface->engage = actor_engage;
	iface->get_engaged = actor_get_engaged;
	iface->tick = actor_tick;
	iface->take = actor_take;
	iface->say = actor_say;
	iface->closes_in = actor_closes_in;
	iface->list_bodies = actor_list_bodies;
	iface->is_hostile = actor_is_hostile;
	iface->get_foe_target = actor_get_foe_target;
	iface->list_piles = actor_list_piles;
	iface->take_from_pile = actor_take_from_pile;
	iface->taunt = actor_taunt;
	iface->get_heal_cost = actor_get_heal_cost;
	iface->cast_heal = actor_cast_heal;
	iface->set_resting = actor_set_resting;
}

/* --- GObject --- */

static void
lf_server_actor_dispose(GObject *object)
{
	LfServerActor *self;

	self = LF_SERVER_ACTOR(object);
	g_clear_object(&self->engaged);
	G_OBJECT_CLASS(lf_server_actor_parent_class)->dispose(object);
}

static void
lf_server_actor_finalize(GObject *object)
{
	LfServerActor *self;

	self = LF_SERVER_ACTOR(object);
	if (self->server != NULL)
		g_object_remove_weak_pointer(G_OBJECT(self->server), (gpointer *)&self->server);
	g_clear_object(&self->body);
	g_clear_pointer(&self->rand, g_rand_free);
	g_free(self->account);
	g_free(self->last_refusal);
	g_free(self->spell);
	g_free(self->path);
	G_OBJECT_CLASS(lf_server_actor_parent_class)->finalize(object);
}

static void
lf_server_actor_class_init(LfServerActorClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_server_actor_dispose;
	object_class->finalize = lf_server_actor_finalize;
}

static void
lf_server_actor_init(LfServerActor *self)
{
	(void)self;
}

LfServerActor *
lf_server_actor_new(
	LfServer     *server,
	const gchar  *account,
	LfServerBody *body,
	gboolean      driven
){
	LfServerActor *self;

	g_return_val_if_fail(LF_IS_SERVER(server), NULL);
	g_return_val_if_fail(account != NULL, NULL);
	g_return_val_if_fail(LF_IS_SERVER_BODY(body), NULL);

	self = (LfServerActor *)g_object_new(LF_TYPE_SERVER_ACTOR, NULL);
	self->server = server;
	g_object_add_weak_pointer(G_OBJECT(server), (gpointer *)&self->server);
	self->account = g_strdup(account);
	self->body = (LfServerBody *)g_object_ref(body);
	self->driven = driven;
	/* the aim's dice: repeatable per account */
	self->rand = g_rand_new_with_seed(g_str_hash(account));
	return self;
}

const gchar *
lf_server_actor_get_account(LfServerActor *self)
{
	g_return_val_if_fail(LF_IS_SERVER_ACTOR(self), NULL);
	return self->account;
}

LfServerBody *
lf_server_actor_get_body(LfServerActor *self)
{
	g_return_val_if_fail(LF_IS_SERVER_ACTOR(self), NULL);
	return self->body;
}

gboolean
lf_server_actor_is_driven(LfServerActor *self)
{
	g_return_val_if_fail(LF_IS_SERVER_ACTOR(self), FALSE);
	return self->driven;
}

gboolean
lf_server_actor_request(
	LfServerActor *self,
	LfWorldAction  action,
	guint64        target,
	const gchar   *text,
	guint32        number
){
	g_return_val_if_fail(LF_IS_SERVER_ACTOR(self), FALSE);
	return request(self, action, target, text, number);
}

gboolean
lf_server_actor_open_door(
	LfServerActor *self,
	guint64        door
){
	g_return_val_if_fail(LF_IS_SERVER_ACTOR(self), FALSE);

	/* the pick first (a failed lock refuses until the skill changes), then force */
	if (request(self, LF_WORLD_ACTION_PICK, door, NULL, 0))
		return TRUE;
	if (g_strcmp0(self->last_refusal, "you fail to pick the lock") == 0)
		return FALSE;
	return request(self, LF_WORLD_ACTION_BASH, door, NULL, 0);
}

guint
lf_server_actor_get_swings(LfServerActor *self)
{
	g_return_val_if_fail(LF_IS_SERVER_ACTOR(self), 0);
	return self->swings;
}

guint
lf_server_actor_get_whiffs(LfServerActor *self)
{
	g_return_val_if_fail(LF_IS_SERVER_ACTOR(self), 0);
	return self->whiffs;
}

guint
lf_server_actor_get_refusals(LfServerActor *self)
{
	g_return_val_if_fail(LF_IS_SERVER_ACTOR(self), 0);
	return self->refusals;
}

void
lf_server_actor_note_refusal(
	LfServerActor *self,
	const gchar   *why
){
	g_return_if_fail(LF_IS_SERVER_ACTOR(self));

	self->refusals++;
	g_free(self->last_refusal);
	self->last_refusal = g_strdup(why);
}

const gchar *
lf_server_actor_get_last_refusal(LfServerActor *self)
{
	g_return_val_if_fail(LF_IS_SERVER_ACTOR(self), NULL);
	return self->last_refusal;
}

void
lf_server_actor_set_ranged(
	LfServerActor *self,
	gboolean       bow,
	const gchar   *spell,
	guint          reserve
){
	g_return_if_fail(LF_IS_SERVER_ACTOR(self));

	self->bow = bow;
	g_free(self->spell);
	self->spell = g_strdup(spell);
	self->reserve = reserve;
}

guint
lf_server_actor_get_shots(LfServerActor *self)
{
	g_return_val_if_fail(LF_IS_SERVER_ACTOR(self), 0);
	return self->shots;
}

guint
lf_server_actor_get_casts(LfServerActor *self)
{
	g_return_val_if_fail(LF_IS_SERVER_ACTOR(self), 0);
	return self->casts;
}

guint
lf_server_actor_get_path_count(LfServerActor *self)
{
	g_return_val_if_fail(LF_IS_SERVER_ACTOR(self), 0);
	return self->paths;
}
