/*
 * lf-sfx.c - sound effect playback with positional attenuation
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M3 contract (U3.0): the type exists and the parts other units build on are real.
 * Functions marked "M3 contract stub" are U3.8's to implement; see
 * docs/design/m3-contract.org.
 */

#include "librefall.h"

struct _LfSfx {
	GObject         parent_instance;

	LfConfig       *config;    /* owned */
	LfSoundLibrary *library;   /* owned */
	LfSession      *session;   /* weak */
};

G_DEFINE_FINAL_TYPE(LfSfx, lf_sfx, G_TYPE_OBJECT)

static void
lf_sfx_dispose(GObject *object)
{
	LfSfx *self;

	self = LF_SFX(object);
	g_clear_weak_pointer(&self->session);
	g_clear_object(&self->library);
	g_clear_object(&self->config);
	G_OBJECT_CLASS(lf_sfx_parent_class)->dispose(object);
}

static void
lf_sfx_class_init(LfSfxClass *klass)
{
	G_OBJECT_CLASS(klass)->dispose = lf_sfx_dispose;
}

static void
lf_sfx_init(LfSfx *self)
{
	(void)self;
}

/* implemented by the contract (LfGame creates one when DAGGER.SND exists) */
LfSfx *
lf_sfx_new(
	LfConfig       *config,
	LfSoundLibrary *library
){
	LfSfx *self;

	g_return_val_if_fail(LF_IS_CONFIG(config), NULL);
	g_return_val_if_fail(LF_IS_SOUND_LIBRARY(library), NULL);

	self = (LfSfx *)g_object_new(LF_TYPE_SFX, NULL);
	self->config = (LfConfig *)g_object_ref(config);
	self->library = (LfSoundLibrary *)g_object_ref(library);
	return self;
}

/* M3 contract stub: U3.8 implements it */
void
lf_sfx_attach_session(
	LfSfx     *self,
	LfSession *session
){
	g_return_if_fail(LF_IS_SFX(self));
	(void)session;
}

/* M3 contract stub: U3.8 implements it */
void
lf_sfx_set_listener(
	LfSfx        *self,
	const gfloat *position,
	const gfloat *forward
){
	g_return_if_fail(LF_IS_SFX(self));
	(void)position;
	(void)forward;
}

/* M3 contract stub: U3.8 implements it */
gboolean
lf_sfx_play(
	LfSfx        *self,
	gint          clip,
	const gfloat *position,
	gfloat        volume
){
	g_return_val_if_fail(LF_IS_SFX(self), FALSE);
	(void)clip;
	(void)position;
	(void)volume;
	return FALSE;
}

/* M3 contract stub: U3.8 implements it */
void
lf_sfx_update(LfSfx *self)
{
	g_return_if_fail(LF_IS_SFX(self));
}

/* M3 contract stub: U3.8 implements it */
void
lf_sfx_stop_all(LfSfx *self)
{
	g_return_if_fail(LF_IS_SFX(self));
}
