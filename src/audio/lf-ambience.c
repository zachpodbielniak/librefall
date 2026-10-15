/*
 * lf-ambience.c - random ambient sound effects
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M4 contract (U4.0): the object and its getters are real; choosing and
 * playing are stubs ("M4 contract stub: U4.5 implements it") that stay
 * silent until U4.5 (m4-music) lands.
 */

#include "librefall.h"

struct _LfAmbience {
	GObject          parent_instance;

	LfConfig        *config;
	LfAmbientPreset  preset;
	guint            played;
};

G_DEFINE_FINAL_TYPE(LfAmbience, lf_ambience, G_TYPE_OBJECT)

static void
lf_ambience_dispose(GObject *object)
{
	LfAmbience *self;

	self = LF_AMBIENCE(object);
	g_clear_object(&self->config);

	G_OBJECT_CLASS(lf_ambience_parent_class)->dispose(object);
}

static void
lf_ambience_class_init(LfAmbienceClass *klass)
{
	G_OBJECT_CLASS(klass)->dispose = lf_ambience_dispose;
}

static void
lf_ambience_init(LfAmbience *self)
{
	self->preset = LF_AMBIENT_PRESET_NONE;
	self->played = 0;
}

LfAmbience *
lf_ambience_new(LfConfig *config)
{
	LfAmbience *self;

	g_return_val_if_fail(LF_IS_CONFIG(config), NULL);

	self = (LfAmbience *)g_object_new(LF_TYPE_AMBIENCE, NULL);
	self->config = (LfConfig *)g_object_ref(config);
	return self;
}

/* M4 contract stub: U4.5 implements it */
LfAmbientPreset
lf_ambience_select_preset(LfSession *session)
{
	g_return_val_if_fail(LF_IS_SESSION(session), LF_AMBIENT_PRESET_NONE);

	return LF_AMBIENT_PRESET_NONE;
}

/* M4 contract stub: U4.5 implements it */
void
lf_ambience_update(
	LfAmbience *self,
	LfSession  *session,
	gdouble     dt
){
	g_return_if_fail(LF_IS_AMBIENCE(self));
	g_return_if_fail(LF_IS_SESSION(session));

	(void)dt;
}

LfAmbientPreset
lf_ambience_get_preset(LfAmbience *self)
{
	g_return_val_if_fail(LF_IS_AMBIENCE(self), LF_AMBIENT_PRESET_NONE);

	return self->preset;
}

guint
lf_ambience_get_played_count(LfAmbience *self)
{
	g_return_val_if_fail(LF_IS_AMBIENCE(self), 0);

	return self->played;
}
