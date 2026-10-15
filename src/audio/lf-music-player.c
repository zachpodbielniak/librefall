/*
 * lf-music-player.c - plays the song manager's MIDI.BSA songs
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M4 contract (U4.0): the SoundFont search is real; the player is a
 * stub ("M4 contract stub: U4.4 implements it"): lf_music_player_new()
 * fails with LF_ERROR_NOT_IMPLEMENTED, so the game stays silent until
 * U4.4 (m4-music) and libregnum's LrgMidiSynth land.
 */

#include "librefall.h"

static const gchar * const soundfont_candidates[] = {
	"/usr/share/soundfonts/default.sf2",
	"/usr/share/soundfonts/FluidR3_GM.sf2",
	"/usr/share/sounds/sf2/FluidR3_GM.sf2",
	NULL
};

const gchar * const *
lf_music_player_get_soundfont_candidates(void)
{
	return soundfont_candidates;
}

/*
 * lf_music_player_find_soundfont:
 * An explicit audio.soundfont that is missing is an error (the same rule
 * as an explicit data path), never a fall back to the candidates.
 */
gchar *
lf_music_player_find_soundfont(
	LfConfig  *config,
	GError   **error
){
	g_autofree gchar *configured = NULL;
	guint i;

	g_return_val_if_fail(LF_IS_CONFIG(config), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	g_object_get(config, "audio-soundfont", &configured, NULL);
	if (configured != NULL && configured[0] != '\0') {
		if (g_file_test(configured, G_FILE_TEST_IS_REGULAR))
			return g_steal_pointer(&configured);
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		            "audio.soundfont %s does not exist", configured);
		return NULL;
	}

	for (i = 0; soundfont_candidates[i] != NULL; i++) {
		if (g_file_test(soundfont_candidates[i], G_FILE_TEST_IS_REGULAR))
			return g_strdup(soundfont_candidates[i]);
	}
	g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
	            "no SoundFont: set audio.soundfont or install one at %s "
	            "(Fedora package fluid-soundfont-gm); the music stays off",
	            soundfont_candidates[0]);
	return NULL;
}

struct _LfMusicPlayer {
	GObject   parent_instance;

	LfConfig *config;
	gchar    *song;
};

G_DEFINE_FINAL_TYPE(LfMusicPlayer, lf_music_player, G_TYPE_OBJECT)

static void
lf_music_player_dispose(GObject *object)
{
	LfMusicPlayer *self;

	self = LF_MUSIC_PLAYER(object);
	g_clear_object(&self->config);

	G_OBJECT_CLASS(lf_music_player_parent_class)->dispose(object);
}

static void
lf_music_player_finalize(GObject *object)
{
	LfMusicPlayer *self;

	self = LF_MUSIC_PLAYER(object);
	g_free(self->song);

	G_OBJECT_CLASS(lf_music_player_parent_class)->finalize(object);
}

static void
lf_music_player_class_init(LfMusicPlayerClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_music_player_dispose;
	object_class->finalize = lf_music_player_finalize;
}

static void
lf_music_player_init(LfMusicPlayer *self)
{
	self->song = NULL;
}

/* M4 contract stub: U4.4 implements it */
LfMusicPlayer *
lf_music_player_new(
	LfConfig  *config,
	LfVfs     *vfs,
	GError   **error
){
	g_return_val_if_fail(LF_IS_CONFIG(config), NULL);
	g_return_val_if_fail(LF_IS_VFS(vfs), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	g_set_error(error, LF_ERROR, LF_ERROR_NOT_IMPLEMENTED,
	            "lf_music_player_new: M4 contract stub (U4.4)");
	return NULL;
}

/* M4 contract stub: U4.4 implements it */
void
lf_music_player_attach(
	LfMusicPlayer *self,
	LfMusic       *music,
	LfSession     *session
){
	g_return_if_fail(LF_IS_MUSIC_PLAYER(self));
	g_return_if_fail(music == NULL || LF_IS_MUSIC(music));
	g_return_if_fail(session == NULL || LF_IS_SESSION(session));
}

/* M4 contract stub: U4.4 implements it */
gboolean
lf_music_player_play(
	LfMusicPlayer  *self,
	const gchar    *song,
	GError        **error
){
	g_return_val_if_fail(LF_IS_MUSIC_PLAYER(self), FALSE);
	g_return_val_if_fail(song != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	g_set_error(error, LF_ERROR, LF_ERROR_NOT_IMPLEMENTED,
	            "lf_music_player_play: M4 contract stub (U4.4)");
	return FALSE;
}

/* M4 contract stub: U4.4 implements it */
void
lf_music_player_stop(LfMusicPlayer *self)
{
	g_return_if_fail(LF_IS_MUSIC_PLAYER(self));
}

/* M4 contract stub: U4.4 implements it */
void
lf_music_player_update(
	LfMusicPlayer *self,
	gdouble        delta
){
	g_return_if_fail(LF_IS_MUSIC_PLAYER(self));

	(void)delta;
}

gboolean
lf_music_player_is_playing(LfMusicPlayer *self)
{
	g_return_val_if_fail(LF_IS_MUSIC_PLAYER(self), FALSE);

	return self->song != NULL;
}

const gchar *
lf_music_player_get_song(LfMusicPlayer *self)
{
	g_return_val_if_fail(LF_IS_MUSIC_PLAYER(self), NULL);

	return self->song;
}
