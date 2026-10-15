/*
 * lf-activation.c - what the player's "activate" does
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M2 contract stub (U2.0).  U2.5 ports Daggerfall Unity's
 * PlayerActivate (MIT) here.  The stub keeps the mode; activation
 * reports LF_ERROR_NOT_IMPLEMENTED.
 */

#include "librefall.h"

#include <string.h>

struct _LfActivation {
	GObject           parent_instance;

	LfConfig         *config;   /* owned */
	LfHookBus        *hooks;    /* owned */
	LfWorld          *world;    /* owned */
	LfActionSystem   *actions;  /* owned */
	LfActivationMode  mode;
};

G_DEFINE_FINAL_TYPE(LfActivation, lf_activation, G_TYPE_OBJECT)

enum {
	SIGNAL_MESSAGE,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

static void
lf_activation_dispose(GObject *object)
{
	LfActivation *self;

	self = LF_ACTIVATION(object);
	g_clear_object(&self->actions);
	g_clear_object(&self->world);
	g_clear_object(&self->hooks);
	g_clear_object(&self->config);

	G_OBJECT_CLASS(lf_activation_parent_class)->dispose(object);
}

static void
lf_activation_class_init(LfActivationClass *klass)
{
	G_OBJECT_CLASS(klass)->dispose = lf_activation_dispose;

	/* documented in the header (LfActivation::message); emitted from U2.5 */
	signals[SIGNAL_MESSAGE] = g_signal_new("message",
		G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
		G_TYPE_NONE, 1, G_TYPE_STRING);
}

static void
lf_activation_init(LfActivation *self)
{
	self->mode = LF_ACTIVATION_MODE_GRAB;
}

LfActivation *
lf_activation_new(
	LfConfig       *config,
	LfHookBus      *hooks,
	LfWorld        *world,
	LfActionSystem *actions
){
	LfActivation *self;

	g_return_val_if_fail(LF_IS_CONFIG(config), NULL);
	g_return_val_if_fail(LF_IS_HOOK_BUS(hooks), NULL);
	g_return_val_if_fail(LF_IS_WORLD(world), NULL);
	g_return_val_if_fail(LF_IS_ACTION_SYSTEM(actions), NULL);

	self = (LfActivation *)g_object_new(LF_TYPE_ACTIVATION, NULL);
	self->config = (LfConfig *)g_object_ref(config);
	self->hooks = (LfHookBus *)g_object_ref(hooks);
	self->world = (LfWorld *)g_object_ref(world);
	self->actions = (LfActionSystem *)g_object_ref(actions);
	return self;
}

LfActivationMode
lf_activation_get_mode(LfActivation *self)
{
	g_return_val_if_fail(LF_IS_ACTIVATION(self), LF_ACTIVATION_MODE_GRAB);

	return self->mode;
}

void
lf_activation_set_mode(
	LfActivation     *self,
	LfActivationMode  mode
){
	g_return_if_fail(LF_IS_ACTIVATION(self));

	self->mode = mode;
}

/* clears a result to "nothing happened" */
static void
result_clear(LfActivationResult *result)
{
	if (result == NULL)
		return;
	memset(result, 0, sizeof(*result));
	result->outcome = LF_ACTIVATION_OUTCOME_NOTHING;
}

/* stub: U2.5 */
gboolean
lf_activation_activate(
	LfActivation        *self,
	const gfloat        *eye,
	const gfloat        *direction,
	LfActivationResult  *out_result,
	GError             **error
){
	g_return_val_if_fail(LF_IS_ACTIVATION(self), FALSE);
	g_return_val_if_fail(eye != NULL && direction != NULL, FALSE);

	result_clear(out_result);
	g_set_error(error, LF_ERROR, LF_ERROR_NOT_IMPLEMENTED,
	            "%s is not implemented yet (M2 unit U2.5)", G_STRFUNC);
	return FALSE;
}

/* stub: U2.5 */
gboolean
lf_activation_activate_object(
	LfActivation        *self,
	LfSceneObject       *object,
	LfActivationResult  *out_result,
	GError             **error
){
	g_return_val_if_fail(LF_IS_ACTIVATION(self), FALSE);
	g_return_val_if_fail(LF_IS_SCENE_OBJECT(object), FALSE);

	result_clear(out_result);
	g_set_error(error, LF_ERROR, LF_ERROR_NOT_IMPLEMENTED,
	            "%s is not implemented yet (M2 unit U2.5)", G_STRFUNC);
	return FALSE;
}
