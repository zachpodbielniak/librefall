/*
 * lf-video-player.c - plays a VID cinematic or an FLC animation
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M4 contract (U4.0): the object, its getters and skipping are real;
 * opening, decoding and drawing are stubs ("M4 contract stub: U4.8
 * implements it"): the constructors fail with LF_ERROR_NOT_IMPLEMENTED,
 * so the front end skips the intro until U4.8 (m4-video) lands.
 */

#include "librefall.h"

struct _LfVideoPlayer {
	GObject   parent_instance;

	gchar    *name;
	guint     width;
	guint     height;
	gdouble   position;
	guint     frame;
	gboolean  finished;
	gboolean  skipped;
};

G_DEFINE_FINAL_TYPE(LfVideoPlayer, lf_video_player, G_TYPE_OBJECT)

static void
lf_video_player_finalize(GObject *object)
{
	LfVideoPlayer *self;

	self = LF_VIDEO_PLAYER(object);
	g_free(self->name);

	G_OBJECT_CLASS(lf_video_player_parent_class)->finalize(object);
}

static void
lf_video_player_class_init(LfVideoPlayerClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_video_player_finalize;
}

static void
lf_video_player_init(LfVideoPlayer *self)
{
	self->name = NULL;
	self->width = 0;
	self->height = 0;
	self->position = 0.0;
	self->frame = 0;
	self->finished = FALSE;
	self->skipped = FALSE;
}

/* M4 contract stub: U4.8 implements it */
LfVideoPlayer *
lf_video_player_new_from_bytes(
	GBytes       *bytes,
	const gchar  *name,
	GError      **error
){
	g_return_val_if_fail(bytes != NULL, NULL);
	g_return_val_if_fail(name != NULL, NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	g_set_error(error, LF_ERROR, LF_ERROR_NOT_IMPLEMENTED,
	            "lf_video_player_new_from_bytes: M4 contract stub (U4.8)");
	return NULL;
}

/* M4 contract stub: U4.8 implements it */
LfVideoPlayer *
lf_video_player_new_from_vfs(
	LfVfs        *vfs,
	const gchar  *name,
	GError      **error
){
	g_return_val_if_fail(LF_IS_VFS(vfs), NULL);
	g_return_val_if_fail(name != NULL, NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	g_set_error(error, LF_ERROR, LF_ERROR_NOT_IMPLEMENTED,
	            "lf_video_player_new_from_vfs: M4 contract stub (U4.8)");
	return NULL;
}

const gchar *
lf_video_player_get_name(LfVideoPlayer *self)
{
	g_return_val_if_fail(LF_IS_VIDEO_PLAYER(self), NULL);

	return self->name;
}

void
lf_video_player_get_size(
	LfVideoPlayer *self,
	guint         *width,
	guint         *height
){
	g_return_if_fail(LF_IS_VIDEO_PLAYER(self));

	if (width != NULL)
		*width = self->width;
	if (height != NULL)
		*height = self->height;
}

/* M4 contract stub: U4.8 implements it */
gdouble
lf_video_player_get_duration(LfVideoPlayer *self)
{
	g_return_val_if_fail(LF_IS_VIDEO_PLAYER(self), 0.0);

	return 0.0;
}

gdouble
lf_video_player_get_position(LfVideoPlayer *self)
{
	g_return_val_if_fail(LF_IS_VIDEO_PLAYER(self), 0.0);

	return self->position;
}

guint
lf_video_player_get_frame_index(LfVideoPlayer *self)
{
	g_return_val_if_fail(LF_IS_VIDEO_PLAYER(self), 0);

	return self->frame;
}

/* M4 contract stub: U4.8 implements it */
gboolean
lf_video_player_advance(
	LfVideoPlayer *self,
	gdouble        dt
){
	g_return_val_if_fail(LF_IS_VIDEO_PLAYER(self), FALSE);

	(void)dt;
	return FALSE;
}

/* M4 contract stub: U4.8 implements it */
GBytes *
lf_video_player_get_frame_rgba(LfVideoPlayer *self)
{
	g_return_val_if_fail(LF_IS_VIDEO_PLAYER(self), NULL);

	return NULL;
}

gboolean
lf_video_player_is_finished(LfVideoPlayer *self)
{
	g_return_val_if_fail(LF_IS_VIDEO_PLAYER(self), TRUE);

	return self->finished;
}

void
lf_video_player_skip(LfVideoPlayer *self)
{
	g_return_if_fail(LF_IS_VIDEO_PLAYER(self));

	if (self->finished)
		return;
	self->finished = TRUE;
	self->skipped = TRUE;
}

gboolean
lf_video_player_was_skipped(LfVideoPlayer *self)
{
	g_return_val_if_fail(LF_IS_VIDEO_PLAYER(self), FALSE);

	return self->skipped;
}

/* M4 contract stub: U4.8 implements it */
void
lf_video_player_draw(
	LfVideoPlayer *self,
	gint           screen_width,
	gint           screen_height
){
	g_return_if_fail(LF_IS_VIDEO_PLAYER(self));

	(void)screen_width;
	(void)screen_height;
}

/* M4 contract stub: U4.8 implements it */
void
lf_video_player_update_audio(
	LfVideoPlayer *self,
	gfloat         volume
){
	g_return_if_fail(LF_IS_VIDEO_PLAYER(self));

	(void)volume;
}

/* M4 contract stub: U4.8 implements it */
void
lf_video_player_release_gpu(LfVideoPlayer *self)
{
	g_return_if_fail(LF_IS_VIDEO_PLAYER(self));
}
