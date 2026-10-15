/*
 * lf-progression.c - skill advancement, levels, fatigue and encumbrance
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M4 contract (U4.0): the object, its player and its signal are real;
 * the rules are stubs ("M4 contract stub: U4.3 implements it") that do
 * nothing and return the neutral value, so a session behaves exactly as
 * in M3 until U4.3 (m4-progression) lands.
 */

#include "librefall.h"

enum {
	SIGNAL_LEVEL_UP,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

struct _LfProgression {
	GObject    parent_instance;

	LfConfig  *config;
	LfHookBus *hooks;
	LfPlayer  *player;        /* weak pointer */
	gint       bonus_points;
};

G_DEFINE_FINAL_TYPE(LfProgression, lf_progression, G_TYPE_OBJECT)

static void
lf_progression_dispose(GObject *object)
{
	LfProgression *self;

	self = LF_PROGRESSION(object);
	g_clear_weak_pointer(&self->player);
	g_clear_object(&self->config);
	g_clear_object(&self->hooks);

	G_OBJECT_CLASS(lf_progression_parent_class)->dispose(object);
}

static void
lf_progression_class_init(LfProgressionClass *klass)
{
	G_OBJECT_CLASS(klass)->dispose = lf_progression_dispose;

	/* documented in lf-progression.h */
	signals[SIGNAL_LEVEL_UP] = g_signal_new("level-up",
		G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
		G_TYPE_NONE, 2, G_TYPE_INT, G_TYPE_INT);
}

static void
lf_progression_init(LfProgression *self)
{
	self->player = NULL;
	self->bonus_points = 0;
}

LfProgression *
lf_progression_new(
	LfConfig  *config,
	LfHookBus *hooks
){
	LfProgression *self;

	g_return_val_if_fail(LF_IS_CONFIG(config), NULL);
	g_return_val_if_fail(LF_IS_HOOK_BUS(hooks), NULL);

	self = (LfProgression *)g_object_new(LF_TYPE_PROGRESSION, NULL);
	self->config = (LfConfig *)g_object_ref(config);
	self->hooks = (LfHookBus *)g_object_ref(hooks);
	return self;
}

void
lf_progression_set_player(
	LfProgression *self,
	LfPlayer      *player
){
	g_return_if_fail(LF_IS_PROGRESSION(self));
	g_return_if_fail(player == NULL || LF_IS_PLAYER(player));

	g_set_weak_pointer(&self->player, player);
}

LfPlayer *
lf_progression_get_player(LfProgression *self)
{
	g_return_val_if_fail(LF_IS_PROGRESSION(self), NULL);

	return self->player;
}

/* M4 contract stub: U4.3 implements it */
void
lf_progression_step(
	LfProgression *self,
	LfSession     *session,
	gdouble        dt
){
	g_return_if_fail(LF_IS_PROGRESSION(self));
	g_return_if_fail(LF_IS_SESSION(session));

	(void)dt;
}

/* M4 contract stub: U4.3 implements it */
gboolean
lf_progression_check_skills(
	LfProgression *self,
	LfRandom      *random
){
	g_return_val_if_fail(LF_IS_PROGRESSION(self), FALSE);
	g_return_val_if_fail(LF_IS_RANDOM(random), FALSE);

	return FALSE;
}

gint
lf_progression_get_bonus_points(LfProgression *self)
{
	g_return_val_if_fail(LF_IS_PROGRESSION(self), 0);

	return self->bonus_points;
}

/* M4 contract stub: U4.3 implements it */
gboolean
lf_progression_spend_bonus_points(
	LfProgression  *self,
	const gint     *deltas,
	GError        **error
){
	g_return_val_if_fail(LF_IS_PROGRESSION(self), FALSE);
	g_return_val_if_fail(deltas != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	g_set_error(error, LF_ERROR, LF_ERROR_NOT_IMPLEMENTED,
	            "lf_progression_spend_bonus_points: M4 contract stub (U4.3)");
	return FALSE;
}

/* M4 contract stub: U4.3 implements it */
gdouble
lf_progression_get_encumbrance_ratio(LfProgression *self)
{
	g_return_val_if_fail(LF_IS_PROGRESSION(self), 0.0);

	return 0.0;
}

/* M4 contract stub: U4.3 implements it */
gdouble
lf_progression_get_speed_scale(LfProgression *self)
{
	g_return_val_if_fail(LF_IS_PROGRESSION(self), 1.0);

	return 1.0;
}

/* M4 contract stub: U4.3 implements it */
void
lf_progression_recover(
	LfProgression *self,
	gint           minutes,
	gboolean       resting
){
	g_return_if_fail(LF_IS_PROGRESSION(self));

	(void)minutes;
	(void)resting;
}

/* M4 contract stub: U4.3 implements it (an empty dictionary until then) */
GVariant *
lf_progression_save_state(LfProgression *self)
{
	GVariantDict dict;

	g_return_val_if_fail(LF_IS_PROGRESSION(self), NULL);

	g_variant_dict_init(&dict, NULL);
	return g_variant_ref_sink(g_variant_dict_end(&dict));
}

/* M4 contract stub: U4.3 implements it (accepts any dictionary until then) */
gboolean
lf_progression_restore_state(
	LfProgression  *self,
	GVariant       *state,
	GError        **error
){
	g_return_val_if_fail(LF_IS_PROGRESSION(self), FALSE);
	g_return_val_if_fail(state != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "progression state: expected a{sv}, got %s",
		            g_variant_get_type_string(state));
		return FALSE;
	}
	return TRUE;
}
