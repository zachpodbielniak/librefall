/*
 * lf-sound-library.c - DAGGER.SND sound effects by clip index
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M3 contract (U3.0): the type exists and the parts other units build on are real.
 * Functions marked "M3 contract stub" are U3.8's to implement; see
 * docs/design/m3-contract.org.
 */

#include "librefall.h"

struct _LfSoundLibrary {
	GObject    parent_instance;

	LfSndFile *snd;   /* owned */
};

G_DEFINE_FINAL_TYPE(LfSoundLibrary, lf_sound_library, G_TYPE_OBJECT)

static void
lf_sound_library_dispose(GObject *object)
{
	g_clear_object(&LF_SOUND_LIBRARY(object)->snd);
	G_OBJECT_CLASS(lf_sound_library_parent_class)->dispose(object);
}

static void
lf_sound_library_class_init(LfSoundLibraryClass *klass)
{
	G_OBJECT_CLASS(klass)->dispose = lf_sound_library_dispose;
}

static void
lf_sound_library_init(LfSoundLibrary *self)
{
	(void)self;
}

/* M3 contract stub: U3.8 implements it */
LfSoundLibrary *
lf_sound_library_new(
	LfVfs   *vfs,
	GError **error
){
	g_return_val_if_fail(LF_IS_VFS(vfs), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	g_set_error(error, LF_ERROR, LF_ERROR_NOT_IMPLEMENTED,
	            "lf_sound_library_new is not implemented yet (M3 unit U3.8)");
	return NULL;
}

/* M3 contract stub: U3.8 implements it */
guint
lf_sound_library_get_count(LfSoundLibrary *self)
{
	g_return_val_if_fail(LF_IS_SOUND_LIBRARY(self), 0);
	return 0;
}

/* M3 contract stub: U3.8 implements it */
GBytes *
lf_sound_library_get_wav(
	LfSoundLibrary  *self,
	gint             clip,
	GError         **error
){
	g_return_val_if_fail(LF_IS_SOUND_LIBRARY(self), NULL);
	(void)clip;
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	g_set_error(error, LF_ERROR, LF_ERROR_NOT_IMPLEMENTED,
	            "lf_sound_library_get_wav is not implemented yet (M3 unit U3.8)");
	return NULL;
}

/* M3 contract stub: U3.8 implements it */
gdouble
lf_sound_library_get_duration(
	LfSoundLibrary *self,
	gint            clip
){
	g_return_val_if_fail(LF_IS_SOUND_LIBRARY(self), 0.0);
	(void)clip;
	return 0.0;
}
