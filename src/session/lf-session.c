/*
 * lf-session.c - the GPU-free simulation root
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M2 contract stub (U2.0).  U2.6 implements the session, the tick and
 * the headless loop.  lf_session_new() reports LF_ERROR_NOT_IMPLEMENTED,
 * so no stub session ever reaches the other functions; they are
 * written against the fields U2.6 will fill.
 */

#include "librefall.h"

#include <string.h>

struct _LfSession {
	GObject         parent_instance;

	LfConfig       *config;      /* owned */
	LfHookBus      *hooks;       /* owned */
	LfVfs          *vfs;         /* owned */
	LfAssets       *assets;      /* owned */
	LfWorldTime    *clock;       /* owned */
	LfWorld        *world;       /* owned */
	LfPlayerMotor  *motor;       /* owned */
	LfActionSystem *actions;     /* owned */
	LfActivation   *activation;  /* owned */
	gchar          *player_name;
	gchar          *player_class;
	gfloat          yaw;
	gfloat          pitch;
	gdouble         fixed_dt;
	gdouble         time;
	guint64         ticks;
	guint32         seed;
	gint            exit_code;
	gboolean        quit;
};

G_DEFINE_FINAL_TYPE(LfSession, lf_session, G_TYPE_OBJECT)

enum {
	SIGNAL_MESSAGE,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

static void
lf_session_dispose(GObject *object)
{
	LfSession *self;

	self = LF_SESSION(object);
	g_clear_object(&self->activation);
	g_clear_object(&self->actions);
	g_clear_object(&self->motor);
	g_clear_object(&self->world);
	g_clear_object(&self->clock);
	g_clear_object(&self->assets);
	g_clear_object(&self->vfs);
	g_clear_object(&self->hooks);
	g_clear_object(&self->config);

	G_OBJECT_CLASS(lf_session_parent_class)->dispose(object);
}

static void
lf_session_finalize(GObject *object)
{
	LfSession *self;

	self = LF_SESSION(object);
	g_free(self->player_name);
	g_free(self->player_class);

	G_OBJECT_CLASS(lf_session_parent_class)->finalize(object);
}

static void
lf_session_class_init(LfSessionClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_session_dispose;
	object_class->finalize = lf_session_finalize;

	/* documented in lf-session.h (LfSession::message) */
	signals[SIGNAL_MESSAGE] = g_signal_new("message",
		G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
		G_TYPE_NONE, 1, G_TYPE_STRING);
}

static void
lf_session_init(LfSession *self)
{
	(void)self;
}

/* stub: U2.6 opens the archives and builds the world */
LfSession *
lf_session_new(
	LfConfig   *config,
	LfHookBus  *hooks,
	LfVfs      *vfs,
	GError    **error
){
	g_return_val_if_fail(LF_IS_CONFIG(config), NULL);
	g_return_val_if_fail(LF_IS_HOOK_BUS(hooks), NULL);
	g_return_val_if_fail(LF_IS_VFS(vfs), NULL);

	g_set_error(error, LF_ERROR, LF_ERROR_NOT_IMPLEMENTED,
	            "%s is not implemented yet (M2 unit U2.6)", G_STRFUNC);
	return NULL;
}

/* stub: U2.6 runs the tick */
guint
lf_session_step(
	LfSession *self,
	gdouble    delta
){
	g_return_val_if_fail(LF_IS_SESSION(self), 0);

	(void)delta;
	return 0;
}

/* stub: U2.6 */
gboolean
lf_session_run_headless(
	LfSession  *self,
	guint       frames,
	GError    **error
){
	g_return_val_if_fail(LF_IS_SESSION(self), FALSE);

	(void)frames;
	g_set_error(error, LF_ERROR, LF_ERROR_NOT_IMPLEMENTED,
	            "%s is not implemented yet (M2 unit U2.6)", G_STRFUNC);
	return FALSE;
}

/* the first request wins, so a failing assert's code is not overwritten */
void
lf_session_request_quit(
	LfSession *self,
	gint       exit_code
){
	g_return_if_fail(LF_IS_SESSION(self));

	if (self->quit)
		return;
	self->quit = TRUE;
	self->exit_code = exit_code;
}

gboolean
lf_session_get_quit_requested(
	LfSession *self,
	gint      *exit_code
){
	g_return_val_if_fail(LF_IS_SESSION(self), FALSE);

	if (exit_code != NULL)
		*exit_code = self->exit_code;
	return self->quit;
}

guint64
lf_session_get_tick_count(LfSession *self)
{
	g_return_val_if_fail(LF_IS_SESSION(self), 0);

	return self->ticks;
}

gdouble
lf_session_get_time(LfSession *self)
{
	g_return_val_if_fail(LF_IS_SESSION(self), 0.0);

	return self->time;
}

gdouble
lf_session_get_fixed_dt(LfSession *self)
{
	g_return_val_if_fail(LF_IS_SESSION(self), 0.0);

	return self->fixed_dt;
}

void
lf_session_set_fixed_dt(
	LfSession *self,
	gdouble    fixed_dt
){
	g_return_if_fail(LF_IS_SESSION(self));

	self->fixed_dt = fixed_dt > 0.0 ? fixed_dt : 0.0;
}

guint32
lf_session_get_seed(LfSession *self)
{
	g_return_val_if_fail(LF_IS_SESSION(self), 0);

	return self->seed;
}

/* stub: U2.6 owns the seeded source */
gint32
lf_session_random_int_range(
	LfSession *self,
	gint32     begin,
	gint32     end
){
	g_return_val_if_fail(LF_IS_SESSION(self), begin);

	(void)end;
	return begin;
}

/* stub: U2.6 owns the seeded source */
gdouble
lf_session_random_double(LfSession *self)
{
	g_return_val_if_fail(LF_IS_SESSION(self), 0.0);

	return 0.0;
}

/* stub: U2.6 latches the input */
void
lf_session_set_player_input(
	LfSession          *self,
	const LfMotorInput *input
){
	g_return_if_fail(LF_IS_SESSION(self));

	(void)input;
}

void
lf_session_set_player_look(
	LfSession *self,
	gfloat     yaw,
	gfloat     pitch
){
	g_return_if_fail(LF_IS_SESSION(self));

	self->yaw = yaw;
	self->pitch = CLAMP(pitch, -89.0f, 89.0f);
}

void
lf_session_get_player_look(
	LfSession *self,
	gfloat    *yaw,
	gfloat    *pitch
){
	g_return_if_fail(LF_IS_SESSION(self));

	if (yaw != NULL)
		*yaw = self->yaw;
	if (pitch != NULL)
		*pitch = self->pitch;
}

void
lf_session_get_player_position(
	LfSession *self,
	gfloat    *feet
){
	g_return_if_fail(LF_IS_SESSION(self));
	g_return_if_fail(feet != NULL);

	if (self->motor == NULL) {
		memset(feet, 0, 3 * sizeof(gfloat));
		return;
	}
	lf_player_motor_get_position(self->motor, feet);
}

void
lf_session_teleport_player(
	LfSession    *self,
	const gfloat *feet
){
	g_return_if_fail(LF_IS_SESSION(self));
	g_return_if_fail(feet != NULL);

	if (self->motor != NULL)
		lf_player_motor_set_position(self->motor, feet);
}

/* stub: U2.6 casts from the eye through LfActivation */
gboolean
lf_session_activate(
	LfSession           *self,
	LfActivationResult  *out_result,
	GError             **error
){
	g_return_val_if_fail(LF_IS_SESSION(self), FALSE);

	if (out_result != NULL) {
		memset(out_result, 0, sizeof(*out_result));
		out_result->outcome = LF_ACTIVATION_OUTCOME_NOTHING;
	}
	g_set_error(error, LF_ERROR, LF_ERROR_NOT_IMPLEMENTED,
	            "%s is not implemented yet (M2 unit U2.6)", G_STRFUNC);
	return FALSE;
}

const gchar *
lf_session_get_player_name(LfSession *self)
{
	g_return_val_if_fail(LF_IS_SESSION(self), NULL);

	return self->player_name;
}

const gchar *
lf_session_get_player_class(LfSession *self)
{
	g_return_val_if_fail(LF_IS_SESSION(self), NULL);

	return self->player_class;
}

void
lf_session_set_player_character(
	LfSession   *self,
	const gchar *name,
	const gchar *class_name
){
	g_return_if_fail(LF_IS_SESSION(self));
	g_return_if_fail(name != NULL && class_name != NULL);

	g_free(self->player_name);
	g_free(self->player_class);
	self->player_name = g_strdup(name);
	self->player_class = g_strdup(class_name);
}

LfConfig *
lf_session_get_config(LfSession *self)
{
	g_return_val_if_fail(LF_IS_SESSION(self), NULL);

	return self->config;
}

LfHookBus *
lf_session_get_hooks(LfSession *self)
{
	g_return_val_if_fail(LF_IS_SESSION(self), NULL);

	return self->hooks;
}

LfVfs *
lf_session_get_vfs(LfSession *self)
{
	g_return_val_if_fail(LF_IS_SESSION(self), NULL);

	return self->vfs;
}

LfAssets *
lf_session_get_assets(LfSession *self)
{
	g_return_val_if_fail(LF_IS_SESSION(self), NULL);

	return self->assets;
}

LfWorld *
lf_session_get_world(LfSession *self)
{
	g_return_val_if_fail(LF_IS_SESSION(self), NULL);

	return self->world;
}

LfWorldTime *
lf_session_get_world_time(LfSession *self)
{
	g_return_val_if_fail(LF_IS_SESSION(self), NULL);

	return self->clock;
}

LfPlayerMotor *
lf_session_get_player_motor(LfSession *self)
{
	g_return_val_if_fail(LF_IS_SESSION(self), NULL);

	return self->motor;
}

LfActionSystem *
lf_session_get_action_system(LfSession *self)
{
	g_return_val_if_fail(LF_IS_SESSION(self), NULL);

	return self->actions;
}

LfActivation *
lf_session_get_activation(LfSession *self)
{
	g_return_val_if_fail(LF_IS_SESSION(self), NULL);

	return self->activation;
}

void
lf_session_post_message(
	LfSession   *session,
	const gchar *text
){
	g_return_if_fail(LF_IS_SESSION(session));
	g_return_if_fail(text != NULL);

	g_signal_emit(session, signals[SIGNAL_MESSAGE], 0, text);
}
