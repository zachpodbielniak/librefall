/*
 * lf-music.c - the song manager: which MIDI.BSA song plays where
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M4 contract (U4.0): the object, its getters and its signal are real;
 * the rules are stubs ("M4 contract stub: U4.5 implements it") that
 * select nothing, so the session stays silent until U4.5 (m4-music)
 * lands.
 */

#include "librefall.h"

enum {
	SIGNAL_SONG_CHANGED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

struct _LfMusic {
	GObject             parent_instance;

	LfConfig           *config;
	LfHookBus          *hooks;
	LfTables           *tables;       /* nullable */
	LfMusicPlaylist     playlist;
	LfMusicEnvironment  environment;
	gchar              *song;
};

G_DEFINE_FINAL_TYPE(LfMusic, lf_music, G_TYPE_OBJECT)

static void
lf_music_dispose(GObject *object)
{
	LfMusic *self;

	self = LF_MUSIC(object);
	g_clear_object(&self->config);
	g_clear_object(&self->hooks);
	g_clear_object(&self->tables);

	G_OBJECT_CLASS(lf_music_parent_class)->dispose(object);
}

static void
lf_music_finalize(GObject *object)
{
	LfMusic *self;

	self = LF_MUSIC(object);
	g_free(self->song);

	G_OBJECT_CLASS(lf_music_parent_class)->finalize(object);
}

static void
lf_music_class_init(LfMusicClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_music_dispose;
	object_class->finalize = lf_music_finalize;

	/* documented in lf-music.h */
	signals[SIGNAL_SONG_CHANGED] = g_signal_new("song-changed",
		G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
		G_TYPE_NONE, 2, G_TYPE_STRING, LF_TYPE_MUSIC_PLAYLIST);
}

static void
lf_music_init(LfMusic *self)
{
	self->playlist = LF_MUSIC_PLAYLIST_NONE;
	self->environment = LF_MUSIC_ENVIRONMENT_WILDERNESS;
	self->song = NULL;
}

LfMusic *
lf_music_new(
	LfConfig  *config,
	LfHookBus *hooks,
	LfTables  *tables
){
	LfMusic *self;

	g_return_val_if_fail(LF_IS_CONFIG(config), NULL);
	g_return_val_if_fail(LF_IS_HOOK_BUS(hooks), NULL);
	g_return_val_if_fail(tables == NULL || LF_IS_TABLES(tables), NULL);

	self = (LfMusic *)g_object_new(LF_TYPE_MUSIC, NULL);
	self->config = (LfConfig *)g_object_ref(config);
	self->hooks = (LfHookBus *)g_object_ref(hooks);
	self->tables = tables != NULL ? (LfTables *)g_object_ref(tables) : NULL;
	return self;
}

/* M4 contract stub: U4.5 implements it */
LfMusicEnvironment
lf_music_get_environment(LfSession *session)
{
	g_return_val_if_fail(LF_IS_SESSION(session), LF_MUSIC_ENVIRONMENT_WILDERNESS);

	return LF_MUSIC_ENVIRONMENT_WILDERNESS;
}

/* M4 contract stub: U4.5 implements it */
LfMusicPlaylist
lf_music_select_playlist(
	LfMusicEnvironment environment,
	LfMusicWeather     weather,
	gboolean           night,
	gboolean           dungeon_exterior_is_night
){
	(void)environment;
	(void)weather;
	(void)night;
	(void)dungeon_exterior_is_night;
	return LF_MUSIC_PLAYLIST_NONE;
}

/* M4 contract stub: U4.5 implements it */
const gchar * const *
lf_music_get_playlist_songs(
	LfMusic         *self,
	LfMusicPlaylist  playlist,
	gboolean         alternate
){
	g_return_val_if_fail(LF_IS_MUSIC(self), NULL);

	(void)playlist;
	(void)alternate;
	return NULL;
}

/* M4 contract stub: U4.5 implements it */
void
lf_music_update(
	LfMusic   *self,
	LfSession *session,
	gdouble    dt
){
	g_return_if_fail(LF_IS_MUSIC(self));
	g_return_if_fail(LF_IS_SESSION(session));

	(void)dt;
}

/* M4 contract stub: U4.5 implements it */
void
lf_music_song_finished(
	LfMusic   *self,
	LfSession *session
){
	g_return_if_fail(LF_IS_MUSIC(self));
	g_return_if_fail(LF_IS_SESSION(session));
}

LfMusicPlaylist
lf_music_get_playlist(LfMusic *self)
{
	g_return_val_if_fail(LF_IS_MUSIC(self), LF_MUSIC_PLAYLIST_NONE);

	return self->playlist;
}

const gchar *
lf_music_get_song(LfMusic *self)
{
	g_return_val_if_fail(LF_IS_MUSIC(self), NULL);

	return self->song;
}

LfMusicEnvironment
lf_music_get_current_environment(LfMusic *self)
{
	g_return_val_if_fail(LF_IS_MUSIC(self), LF_MUSIC_ENVIRONMENT_WILDERNESS);

	return self->environment;
}
