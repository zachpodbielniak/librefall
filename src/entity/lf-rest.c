/*
 * lf-rest.c - resting and loitering
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M4 contract (U4.0): the object, its getters and its signal are real;
 * starting and stepping a rest are stubs ("M4 contract stub: U4.3
 * implements it"): lf_rest_start() fails with LF_ERROR_NOT_IMPLEMENTED,
 * so the session never rests until U4.3 (m4-progression) lands.
 */

#include "librefall.h"

enum {
	SIGNAL_FINISHED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

struct _LfRest {
	GObject     parent_instance;

	LfConfig   *config;
	LfHookBus  *hooks;
	gboolean    resting;
	LfRestMode  mode;
	gint        hours_requested;
	gint        hours_passed;
};

G_DEFINE_FINAL_TYPE(LfRest, lf_rest, G_TYPE_OBJECT)

static void
lf_rest_dispose(GObject *object)
{
	LfRest *self;

	self = LF_REST(object);
	g_clear_object(&self->config);
	g_clear_object(&self->hooks);

	G_OBJECT_CLASS(lf_rest_parent_class)->dispose(object);
}

static void
lf_rest_class_init(LfRestClass *klass)
{
	G_OBJECT_CLASS(klass)->dispose = lf_rest_dispose;

	/* documented in lf-rest.h */
	signals[SIGNAL_FINISHED] = g_signal_new("finished",
		G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
		G_TYPE_NONE, 2, LF_TYPE_REST_END_REASON, G_TYPE_INT);
}

static void
lf_rest_init(LfRest *self)
{
	self->resting = FALSE;
	self->mode = LF_REST_MODE_UNTIL_HEALED;
	self->hours_requested = 0;
	self->hours_passed = 0;
}

LfRest *
lf_rest_new(
	LfConfig  *config,
	LfHookBus *hooks
){
	LfRest *self;

	g_return_val_if_fail(LF_IS_CONFIG(config), NULL);
	g_return_val_if_fail(LF_IS_HOOK_BUS(hooks), NULL);

	self = (LfRest *)g_object_new(LF_TYPE_REST, NULL);
	self->config = (LfConfig *)g_object_ref(config);
	self->hooks = (LfHookBus *)g_object_ref(hooks);
	return self;
}

/* M4 contract stub: U4.3 implements it */
gboolean
lf_rest_start(
	LfRest      *self,
	LfSession   *session,
	LfRestMode   mode,
	gint         hours,
	GError     **error
){
	g_return_val_if_fail(LF_IS_REST(self), FALSE);
	g_return_val_if_fail(LF_IS_SESSION(session), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	(void)mode;
	(void)hours;
	g_set_error(error, LF_ERROR, LF_ERROR_NOT_IMPLEMENTED,
	            "lf_rest_start: M4 contract stub (U4.3)");
	return FALSE;
}

/* M4 contract stub: U4.3 implements it */
void
lf_rest_step(
	LfRest    *self,
	LfSession *session,
	gdouble    dt
){
	g_return_if_fail(LF_IS_REST(self));
	g_return_if_fail(LF_IS_SESSION(session));

	(void)dt;
}

/* M4 contract stub: U4.3 implements it */
void
lf_rest_cancel(LfRest *self)
{
	g_return_if_fail(LF_IS_REST(self));
}

gboolean
lf_rest_is_resting(LfRest *self)
{
	g_return_val_if_fail(LF_IS_REST(self), FALSE);

	return self->resting;
}

LfRestMode
lf_rest_get_mode(LfRest *self)
{
	g_return_val_if_fail(LF_IS_REST(self), LF_REST_MODE_UNTIL_HEALED);

	return self->mode;
}

gint
lf_rest_get_hours_passed(LfRest *self)
{
	g_return_val_if_fail(LF_IS_REST(self), 0);

	return self->hours_passed;
}

gint
lf_rest_get_hours_requested(LfRest *self)
{
	g_return_val_if_fail(LF_IS_REST(self), 0);

	return self->hours_requested;
}
