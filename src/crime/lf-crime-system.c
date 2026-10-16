/*
 * lf-crime-system.c - crimes, witnesses, guards and the legal reputation of regions
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M6 contract (U6.0) skeleton: the object, its "court" signal and an
 * empty save state are real; the law is a stub ("M6 contract stub: U6.6
 * implements it").  U6.6 ports Daggerfall Unity's crime handling here
 * (MIT License, Copyright (C) 2009-2023 Daggerfall Workshop).
 */

#include "librefall.h"

struct _LfCrimeSystem {
	GObject    parent_instance;

	LfConfig  *config;   /* owned */
	LfHookBus *hooks;    /* owned */
};

G_DEFINE_FINAL_TYPE(LfCrimeSystem, lf_crime_system, G_TYPE_OBJECT)

enum {
	SIGNAL_COURT,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

static void
lf_crime_system_dispose(GObject *object)
{
	LfCrimeSystem *self;

	self = LF_CRIME_SYSTEM(object);
	g_clear_object(&self->config);
	g_clear_object(&self->hooks);
	G_OBJECT_CLASS(lf_crime_system_parent_class)->dispose(object);
}

static void
lf_crime_system_class_init(LfCrimeSystemClass *klass)
{
	G_OBJECT_CLASS(klass)->dispose = lf_crime_system_dispose;

	/* documented in lf-crime-system.h */
	signals[SIGNAL_COURT] = g_signal_new("court", G_TYPE_FROM_CLASS(klass),
		G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 1, LF_TYPE_CRIME);
}

static void
lf_crime_system_init(LfCrimeSystem *self)
{
	(void)self;
}

LfCrimeSystem *
lf_crime_system_new(
	LfConfig  *config,
	LfHookBus *hooks
){
	LfCrimeSystem *self;

	g_return_val_if_fail(LF_IS_CONFIG(config), NULL);
	g_return_val_if_fail(LF_IS_HOOK_BUS(hooks), NULL);

	self = (LfCrimeSystem *)g_object_new(LF_TYPE_CRIME_SYSTEM, NULL);
	self->config = (LfConfig *)g_object_ref(config);
	self->hooks = (LfHookBus *)g_object_ref(hooks);
	return self;
}

/* M6 contract stub: U6.6 implements it */
LfCrime
lf_crime_system_get_crime(LfCrimeSystem *self)
{
	g_return_val_if_fail(LF_IS_CRIME_SYSTEM(self), LF_CRIME_NONE);

	return LF_CRIME_NONE;
}

/* M6 contract stub: U6.6 implements it */
void
lf_crime_system_commit(
	LfCrimeSystem *self,
	LfSession     *session,
	LfCrime        crime,
	gboolean       witnessed
){
	g_return_if_fail(LF_IS_CRIME_SYSTEM(self));

	(void)session;
	(void)crime;
	(void)witnessed;
}

/* M6 contract stub: U6.6 implements it */
void
lf_crime_system_clear_crime(LfCrimeSystem *self)
{
	g_return_if_fail(LF_IS_CRIME_SYSTEM(self));
}

/* M6 contract stub: U6.6 implements it */
gint
lf_crime_system_get_legal_reputation(
	LfCrimeSystem *self,
	gint           region
){
	g_return_val_if_fail(LF_IS_CRIME_SYSTEM(self), 0);

	(void)region;
	return 0;
}

/* M6 contract stub: U6.6 implements it */
gint
lf_crime_system_change_legal_reputation(
	LfCrimeSystem *self,
	gint           region,
	gint           delta,
	const gchar   *reason
){
	g_return_val_if_fail(LF_IS_CRIME_SYSTEM(self), 0);

	(void)region;
	(void)delta;
	(void)reason;
	return 0;
}

/* M6 contract stub: U6.6 implements it */
gboolean
lf_crime_system_is_banished(
	LfCrimeSystem *self,
	gint           region
){
	g_return_val_if_fail(LF_IS_CRIME_SYSTEM(self), FALSE);

	(void)region;
	return FALSE;
}

/* M6 contract stub: U6.6 implements it */
void
lf_crime_system_set_banished(
	LfCrimeSystem *self,
	gint           region,
	gboolean       banished
){
	g_return_if_fail(LF_IS_CRIME_SYSTEM(self));

	(void)region;
	(void)banished;
}

/* M6 contract stub: U6.6 implements it */
gboolean
lf_crime_system_arrest(
	LfCrimeSystem  *self,
	LfSession      *session,
	GError        **error
){
	g_return_val_if_fail(LF_IS_CRIME_SYSTEM(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	(void)session;
	g_set_error(error, LF_ERROR, LF_ERROR_NOT_IMPLEMENTED,
	            "lf_crime_system_arrest: not implemented yet (U6.6)");
	return FALSE;
}

/* M6 contract stub: U6.6 implements it */
void
lf_crime_system_update(
	LfCrimeSystem *self,
	LfSession     *session,
	gdouble        delta
){
	g_return_if_fail(LF_IS_CRIME_SYSTEM(self));

	(void)session;
	(void)delta;
}

/* M6 contract stub: U6.6 implements it */
void
lf_crime_system_reset(LfCrimeSystem *self)
{
	g_return_if_fail(LF_IS_CRIME_SYSTEM(self));
}

/* M6 contract stub: U6.6 implements it (an empty, valid state) */
GVariant *
lf_crime_system_save_state(LfCrimeSystem *self)
{
	GVariantBuilder builder;

	g_return_val_if_fail(LF_IS_CRIME_SYSTEM(self), NULL);

	g_variant_builder_init(&builder, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add(&builder, "{sv}", "version",
	                      g_variant_new_uint32(LF_CRIME_SYSTEM_STATE_VERSION));
	return g_variant_ref_sink(g_variant_builder_end(&builder));
}

/* M6 contract stub: U6.6 implements it (accepts any vardict) */
gboolean
lf_crime_system_restore_state(
	LfCrimeSystem  *self,
	GVariant       *state,
	GError        **error
){
	g_return_val_if_fail(LF_IS_CRIME_SYSTEM(self), FALSE);
	g_return_val_if_fail(state != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "lf_crime_system_restore_state: state is not a{sv}");
		return FALSE;
	}
	return TRUE;
}
