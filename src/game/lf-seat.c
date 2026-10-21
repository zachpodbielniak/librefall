/*
 * lf-seat.c - sit on a chair, bench or stool; a castle throne is not a seat
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M23 (U23.4). Re-derived. No Sit and Loiter code or number.
 *
 * Activate, while rest.sit is on, raycasts 3 m along the look. A hit
 * whose normal points up (ny > 0.5) and whose height above the feet is
 * in [LF_SEAT_LOW, LF_SEAT_HIGH] is a seat, unless the triangle is tagged
 * LF_SEAT_TAG_THRONE. Sitting zeroes the motor's walk and forces crouch;
 * the existing height lerp drops the camera. The sea's input filter is
 * left alone. rest.sit-only refuses lf_rest_start until the player sits,
 * and sitting then starts a loiter. rest.sit-menu raises a one-shot flag
 * the game turns into the rest window. rest.sit-fatigue adds
 * LF_SEAT_FATIGUE_PER_SECOND on pre-update. Sitting is not saved:
 * NEW_GAME and LOAD stand the player up.
 */

#include "librefall.h"

#define SEAT_DATA_KEY "lf-seat"
#define SEAT_OWNER    "seat"
#define SEAT_REACH    (3.0f)

struct _LfSeat {
	GObject parent_instance;

	LfSession *session;       /* weak */
	LfHookBus *hooks;         /* owned, nullable */
	gchar     *owner;

	gboolean   seated;
	gboolean   rest_from_sit; /* this sit started the loiter */
	gboolean   menu_pending;  /* rest.sit-menu, consumed once */
};

G_DEFINE_FINAL_TYPE(LfSeat, lf_seat, G_TYPE_OBJECT)

static gboolean
flag(
	LfSession   *session,
	const gchar *name
){
	gboolean on;

	if (session == NULL || lf_session_get_config(session) == NULL)
		return FALSE;
	on = FALSE;
	g_object_get(lf_session_get_config(session), name, &on, NULL);
	return on;
}

static void
stand(
	LfSeat   *self,
	gboolean  cancel_rest
){
	LfRest *rest;

	if (cancel_rest && self->rest_from_sit && self->session != NULL) {
		rest = lf_session_get_rest(self->session);
		if (rest != NULL && lf_rest_is_resting(rest))
			lf_rest_cancel(rest);
	}
	self->rest_from_sit = FALSE;
	self->seated = FALSE;
	self->menu_pending = FALSE;
}

static void
start_sit_rest(LfSeat *self)
{
	g_autoptr(GError) error = NULL;
	LfRest *rest;

	if (self->session == NULL || !flag(self->session, "rest-sit-only"))
		return;
	rest = lf_session_get_rest(self->session);
	if (rest == NULL)
		return;
	/*
	 * Enemies nearby refuse the rest. Sitting still happens; the player
	 * can try the rest key again once it is quiet.
	 */
	if (lf_rest_start(rest, self->session, LF_REST_MODE_LOITER, 1, &error))
		self->rest_from_sit = TRUE;
	else
		g_debug("seat: loiter did not start (%s)",
		        error != NULL ? error->message : "no rest");
}

static gboolean
on_clear(
	LfHookEvent *event,
	gpointer     user_data
){
	(void)event;
	/* LOAD must not cancel a rest the rest section just restored */
	stand(LF_SEAT(user_data), FALSE);
	return FALSE;
}

static gboolean
on_pre_update(
	LfHookEvent *event,
	gpointer     user_data
){
	LfSeat *self;
	LfEntity *entity;
	gdouble delta;
	gint now;
	gint max;
	gint add;

	self = LF_SEAT(user_data);
	if (self->session == NULL)
		return FALSE;
	if (self->seated && !flag(self->session, "rest-sit"))
		stand(self, TRUE);
	if (!self->seated || !flag(self->session, "rest-sit-fatigue"))
		return FALSE;
	entity = LF_ENTITY(lf_session_get_player(self->session));
	if (entity == NULL)
		return FALSE;
	delta = lf_hook_event_get_double(event, "delta", 0.0);
	if (!(delta > 0.0))
		return FALSE;
	add = (gint)(LF_SEAT_FATIGUE_PER_SECOND * delta);
	if (add <= 0)
		return FALSE;
	now = lf_entity_get_fatigue(entity);
	max = lf_entity_get_max_fatigue(entity);
	if (now >= max)
		return FALSE;
	if (add > max - now)
		add = max - now;
	lf_entity_set_fatigue(entity, now + add);
	return FALSE;
}

static void
lf_seat_dispose(GObject *object)
{
	LfSeat *self;

	self = LF_SEAT(object);
	if (self->hooks != NULL && self->owner != NULL)
		lf_hook_bus_disconnect_owner(self->hooks, self->owner);
	g_clear_object(&self->hooks);
	if (self->session != NULL) {
		g_object_remove_weak_pointer(G_OBJECT(self->session), (gpointer *)&self->session);
		self->session = NULL;
	}
	G_OBJECT_CLASS(lf_seat_parent_class)->dispose(object);
}

static void
lf_seat_finalize(GObject *object)
{
	LfSeat *self;

	self = LF_SEAT(object);
	g_free(self->owner);
	G_OBJECT_CLASS(lf_seat_parent_class)->finalize(object);
}

static void
lf_seat_class_init(LfSeatClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_seat_dispose;
	object_class->finalize = lf_seat_finalize;
}

static void
lf_seat_init(LfSeat *self)
{
	(void)self;
}

LfSeat *
lf_seat_attach(LfSession *session)
{
	LfSeat *self;

	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	self = lf_seat_get_for_session(session);
	if (self != NULL)
		return self;
	self = (LfSeat *)g_object_new(LF_TYPE_SEAT, NULL);
	self->session = session;
	g_object_add_weak_pointer(G_OBJECT(session), (gpointer *)&self->session);
	g_object_set_data_full(G_OBJECT(session), SEAT_DATA_KEY, self, g_object_unref);
	if (lf_session_get_hooks(session) != NULL) {
		self->hooks = (LfHookBus *)g_object_ref(lf_session_get_hooks(session));
		self->owner = g_strdup_printf("%s:%p", SEAT_OWNER, (gpointer)self);
		lf_hook_bus_connect_full(self->hooks, LF_HOOK_PRE_UPDATE, self->owner,
		                         on_pre_update, self, NULL, 0);
		lf_hook_bus_connect_full(self->hooks, LF_HOOK_NEW_GAME, self->owner,
		                         on_clear, self, NULL, 0);
		lf_hook_bus_connect_full(self->hooks, LF_HOOK_LOAD, self->owner,
		                         on_clear, self, NULL, 0);
	}
	return self;
}

LfSeat *
lf_seat_get_for_session(LfSession *session)
{
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	return (LfSeat *)g_object_get_data(G_OBJECT(session), SEAT_DATA_KEY);
}

gboolean
lf_seat_is_seated(LfSeat *self)
{
	g_return_val_if_fail(LF_IS_SEAT(self), FALSE);

	return self->seated;
}

gboolean
lf_seat_activate(
	LfSession    *session,
	const gfloat *eye,
	const gfloat *direction
){
	LfSeat *self;
	LfWorld *world;
	LfCollisionWorld *collision;
	LfCollisionHit hit;
	gfloat feet[3];
	gfloat height;

	g_return_val_if_fail(LF_IS_SESSION(session), FALSE);
	g_return_val_if_fail(eye != NULL && direction != NULL, FALSE);

	self = lf_seat_get_for_session(session);
	if (self == NULL || !flag(session, "rest-sit"))
		return FALSE;
	if (self->seated) {
		stand(self, TRUE);
		return TRUE;
	}
	world = lf_session_get_world(session);
	collision = world != NULL ? lf_world_get_collision(world) : NULL;
	if (collision == NULL || !lf_collision_world_raycast(collision, eye, direction, SEAT_REACH, &hit))
		return FALSE;
	/* a wall's normal is horizontal; a floor under the feet is too low */
	if (hit.normal[1] <= 0.5f)
		return FALSE;
	if (hit.tag == LF_SEAT_TAG_THRONE)
		return FALSE;
	lf_session_get_player_position(session, feet);
	height = hit.position[1] - feet[1];
	if (height < LF_SEAT_LOW || height > LF_SEAT_HIGH)
		return FALSE;
	self->seated = TRUE;
	if (flag(session, "rest-sit-menu"))
		self->menu_pending = TRUE;
	start_sit_rest(self);
	return TRUE;
}

void
lf_seat_apply_input(
	LfSession    *session,
	LfMotorInput *input
){
	LfSeat *self;

	g_return_if_fail(LF_IS_SESSION(session));
	g_return_if_fail(input != NULL);

	self = lf_seat_get_for_session(session);
	if (self == NULL || !self->seated || !flag(session, "rest-sit"))
		return;
	input->forward = 0.0f;
	input->right = 0.0f;
	input->up = 0.0f;
	input->jump = FALSE;
	input->crouch = TRUE;
}

gboolean
lf_seat_rest_key_allowed(LfSession *session)
{
	LfSeat *self;

	if (session == NULL || !LF_IS_SESSION(session))
		return TRUE;
	self = lf_seat_get_for_session(session);
	if (self == NULL || !flag(session, "rest-sit-only"))
		return TRUE;
	return self->seated;
}

gboolean
lf_seat_take_rest_menu(LfSession *session)
{
	LfSeat *self;

	g_return_val_if_fail(LF_IS_SESSION(session), FALSE);

	self = lf_seat_get_for_session(session);
	if (self == NULL || !self->menu_pending)
		return FALSE;
	self->menu_pending = FALSE;
	return TRUE;
}
