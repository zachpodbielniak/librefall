/*
 * lf-music-player.c - plays the song manager's MIDI.BSA songs
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The presentation half of the music (U4.4): MIDI.BSA songs are HMI
 * files; lf_midi_bsa_get_smf() converts one to a Standard MIDI File with
 * "loopStart"/"loopEnd" markers, and libregnum's LrgMidiSynth (the
 * vendored TinySoundFont / TinyMidiLoader) renders it through a
 * SoundFont.  The player follows LfMusic::song-changed, crossfades
 * between songs, applies the music and master volumes every frame and
 * reports the end of a song that does not loop back to the song
 * manager.  Daggerfall Unity's DaggerfallSongPlayer plays the same role
 * with its own MIDI sequencer and synthesizer.
 *
 * LrgMidiSynth exists in libregnum from the feat/midi-synth branch on;
 * built against an older libregnum (no LRG_AUDIO_HAS_MIDI_SYNTH) the
 * player cannot be created (LF_ERROR_UNSUPPORTED) and the game stays
 * silent, as with no SoundFont.
 */

#include "librefall.h"

#include <libregnum.h>

/* how much is rendered per call while headless (no stream) */
#define HEADLESS_CHUNK_FRAMES (1024)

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
	GObject       parent_instance;

	LfConfig     *config;
	gchar        *song;
	gdouble       volume;

#ifdef LRG_AUDIO_HAS_MIDI_SYNTH
	LfMidiBsa    *bsa;
	LrgMidiSynth *synth;
	gfloat       *scratch;          /* headless rendering, discarded */
	gdouble       headless_backlog; /* frames owed to the headless clock */
	gboolean      reported;         /* the song's end was reported */
#endif

	LfMusic      *music;            /* owned while attached */
	LfSession    *session;          /* weak pointer */
	gulong        song_changed_id;
};

G_DEFINE_FINAL_TYPE(LfMusicPlayer, lf_music_player, G_TYPE_OBJECT)

static void
detach(LfMusicPlayer *self)
{
	if (self->music != NULL) {
		g_clear_signal_handler(&self->song_changed_id, self->music);
		g_clear_object(&self->music);
	}
	if (self->session != NULL) {
		g_object_remove_weak_pointer(G_OBJECT(self->session), (gpointer *)&self->session);
		self->session = NULL;
	}
}

static void
lf_music_player_dispose(GObject *object)
{
	LfMusicPlayer *self;

	self = LF_MUSIC_PLAYER(object);
	detach(self);
#ifdef LRG_AUDIO_HAS_MIDI_SYNTH
	if (self->synth != NULL)
		lrg_midi_synth_stop_stream(self->synth);
	g_clear_object(&self->synth);
	g_clear_object(&self->bsa);
#endif
	g_clear_object(&self->config);

	G_OBJECT_CLASS(lf_music_player_parent_class)->dispose(object);
}

static void
lf_music_player_finalize(GObject *object)
{
	LfMusicPlayer *self;

	self = LF_MUSIC_PLAYER(object);
	g_free(self->song);
#ifdef LRG_AUDIO_HAS_MIDI_SYNTH
	g_free(self->scratch);
#endif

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
	self->volume = 1.0;
}

/* audio.music-volume x audio.master-volume */
static gdouble
configured_volume(LfConfig *config)
{
	gdouble music;
	gdouble master;

	g_object_get(config, "audio-music-volume", &music, "audio-master-volume", &master, NULL);
	return CLAMP(music * master, 0.0, 1.0);
}

LfMusicPlayer *
lf_music_player_new(
	LfConfig  *config,
	LfVfs     *vfs,
	GError   **error
){
	return lf_music_player_new_full(config, vfs, TRUE, error);
}

/*
 * lf_music_player_new_full:
 * 1. the SoundFont (searched; a set but missing audio.soundfont fails);
 * 2. MIDI.BSA from the data files;
 * 3. the synthesizer with the bank loaded;
 * 4. the stream when asked for and the device is open.
 */
LfMusicPlayer *
lf_music_player_new_full(
	LfConfig  *config,
	LfVfs     *vfs,
	gboolean   open_device,
	GError   **error
){
#ifdef LRG_AUDIO_HAS_MIDI_SYNTH
	g_autoptr(LfMusicPlayer) self = NULL;
	g_autoptr(GBytes) bsa_bytes = NULL;
	g_autoptr(GError) local = NULL;
	g_autofree gchar *soundfont = NULL;

	g_return_val_if_fail(LF_IS_CONFIG(config), NULL);
	g_return_val_if_fail(LF_IS_VFS(vfs), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	/* 1. the SoundFont */
	soundfont = lf_music_player_find_soundfont(config, error);
	if (soundfont == NULL)
		return NULL;

	self = (LfMusicPlayer *)g_object_new(LF_TYPE_MUSIC_PLAYER, NULL);
	self->config = (LfConfig *)g_object_ref(config);
	self->volume = configured_volume(config);

	/* 2. MIDI.BSA */
	bsa_bytes = lf_vfs_map_arena2(vfs, "MIDI.BSA", &local);
	if (bsa_bytes == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no MIDI.BSA: %s", local->message);
		return NULL;
	}
	self->bsa = lf_midi_bsa_new_from_bytes(bsa_bytes, &local);
	if (self->bsa == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "MIDI.BSA: %s", local->message);
		return NULL;
	}

	/* 3. the synthesizer */
	self->synth = lrg_midi_synth_new(LRG_MIDI_SYNTH_DEFAULT_SAMPLE_RATE);
	if (!lrg_midi_synth_load_soundfont(self->synth, soundfont, &local)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "SoundFont %s: %s",
		            soundfont, local->message);
		return NULL;
	}
	lrg_midi_synth_set_volume(self->synth, (gfloat)self->volume);

	/* 4. the stream, or headless rendering */
	if (open_device && grl_audio_device_is_ready(grl_audio_device_get_default())) {
		if (!lrg_midi_synth_start_stream(self->synth, &local)) {
			g_debug("music: no stream (%s), rendering headless", local->message);
			g_clear_error(&local);
		}
	}
	if (!lrg_midi_synth_has_stream(self->synth))
		self->scratch = g_new0(gfloat, 2 * HEADLESS_CHUNK_FRAMES);

	g_debug("music: SoundFont %s, %u songs in MIDI.BSA, %s", soundfont,
	        lf_midi_bsa_get_count(self->bsa),
	        lrg_midi_synth_has_stream(self->synth) ? "streaming" : "headless");
	return g_steal_pointer(&self);
#else
	g_return_val_if_fail(LF_IS_CONFIG(config), NULL);
	g_return_val_if_fail(LF_IS_VFS(vfs), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	(void)open_device;
	g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED,
	            "this libregnum has no MIDI synthesizer (LrgMidiSynth); the music stays off");
	return NULL;
#endif
}

/* LfMusic::song-changed: follow the song manager */
static void
on_song_changed(
	LfMusic         *music,
	const gchar     *song,
	LfMusicPlaylist  playlist,
	gpointer         user_data
){
	LfMusicPlayer *self;
	g_autoptr(GError) error = NULL;

	self = LF_MUSIC_PLAYER(user_data);
	(void)music;
	(void)playlist;
	if (song == NULL) {
		lf_music_player_stop(self);
		return;
	}
	if (!lf_music_player_play(self, song, &error))
		g_warning("music: %s", error->message);
}

void
lf_music_player_attach(
	LfMusicPlayer *self,
	LfMusic       *music,
	LfSession     *session
){
	g_return_if_fail(LF_IS_MUSIC_PLAYER(self));
	g_return_if_fail(music == NULL || LF_IS_MUSIC(music));
	g_return_if_fail(session == NULL || LF_IS_SESSION(session));

	detach(self);
	if (music == NULL)
		return;

	self->music = (LfMusic *)g_object_ref(music);
	self->song_changed_id = g_signal_connect(music, "song-changed",
	                                         G_CALLBACK(on_song_changed), self);
	if (session != NULL) {
		self->session = session;
		g_object_add_weak_pointer(G_OBJECT(session), (gpointer *)&self->session);
	}

	/* whatever plays already */
	if (lf_music_get_song(music) != NULL)
		on_song_changed(music, lf_music_get_song(music), lf_music_get_playlist(music), self);
}

gboolean
lf_music_player_play(
	LfMusicPlayer  *self,
	const gchar    *song,
	GError        **error
){
#ifdef LRG_AUDIO_HAS_MIDI_SYNTH
	g_autoptr(GBytes) smf = NULL;
	g_autoptr(LfSmfInfo) info = NULL;
	g_autoptr(GError) local = NULL;
	gboolean loop;
	gint index;

	g_return_val_if_fail(LF_IS_MUSIC_PLAYER(self), FALSE);
	g_return_val_if_fail(song != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (g_strcmp0(self->song, song) == 0 && lrg_midi_synth_is_playing(self->synth))
		return TRUE;

	/* the HMI record, converted */
	index = lf_midi_bsa_find_song(self->bsa, song);
	if (index < 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "MIDI.BSA has no song %s", song);
		return FALSE;
	}
	smf = lf_midi_bsa_get_smf(self->bsa, (guint)index, &local);
	if (smf == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "song %s: %s", song,
		            local != NULL ? local->message : "no data");
		return FALSE;
	}

	/* songs with loop markers loop there; others play once */
	info = lf_smf_info_new_from_bytes(smf, NULL);
	loop = info != NULL && lf_smf_info_get_marker_count(info, LF_HMI_LOOP_START_MARKER) > 0;

	if (!lrg_midi_synth_play(self->synth, smf, loop,
	                         lrg_midi_synth_is_playing(self->synth) ? LF_MUSIC_PLAYER_CROSSFADE : 0.0,
	                         &local)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "song %s: %s", song, local->message);
		return FALSE;
	}

	g_free(self->song);
	self->song = g_strdup(song);
	self->reported = FALSE;
	g_debug("music: playing %s%s", song, loop ? " (looped)" : "");
	return TRUE;
#else
	g_return_val_if_fail(LF_IS_MUSIC_PLAYER(self), FALSE);
	g_return_val_if_fail(song != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED, "no MIDI synthesizer");
	return FALSE;
#endif
}

void
lf_music_player_stop(LfMusicPlayer *self)
{
	g_return_if_fail(LF_IS_MUSIC_PLAYER(self));

#ifdef LRG_AUDIO_HAS_MIDI_SYNTH
	if (self->synth != NULL)
		lrg_midi_synth_stop(self->synth, LF_MUSIC_PLAYER_CROSSFADE);
#endif
	g_clear_pointer(&self->song, g_free);
}

/*
 * lf_music_player_update:
 * 1. the volume (the synthesizer ramps it);
 * 2. the samples: the stream's free buffers, or headless the frames of
 *    @delta (rendered and discarded, so the song keeps its time);
 * 3. a song that ended is reported once to the song manager, which
 *    answers with the next song through song-changed.
 */
void
lf_music_player_update(
	LfMusicPlayer *self,
	gdouble        delta
){
	g_return_if_fail(LF_IS_MUSIC_PLAYER(self));

#ifdef LRG_AUDIO_HAS_MIDI_SYNTH
	/* 1. volume */
	self->volume = configured_volume(self->config);
	lrg_midi_synth_set_volume(self->synth, (gfloat)self->volume);

	/* 2. samples */
	if (lrg_midi_synth_has_stream(self->synth)) {
		lrg_midi_synth_update(self->synth);
	} else if (delta > 0.0) {
		self->headless_backlog += delta * (gdouble)lrg_midi_synth_get_sample_rate(self->synth);
		while (self->headless_backlog >= 1.0) {
			guint frames;

			frames = (guint)MIN(self->headless_backlog, (gdouble)HEADLESS_CHUNK_FRAMES);
			lrg_midi_synth_render(self->synth, self->scratch, frames);
			self->headless_backlog -= (gdouble)frames;
		}
	}

	/* 3. the end of a song that does not loop */
	if (self->song != NULL && !self->reported && lrg_midi_synth_is_finished(self->synth)) {
		self->reported = TRUE;
		if (self->music != NULL && self->session != NULL)
			lf_music_song_finished(self->music, self->session);
	}
#else
	/* no synthesizer: only the volume is followed */
	(void)delta;
	if (self->config != NULL)
		self->volume = configured_volume(self->config);
#endif
}

gboolean
lf_music_player_is_playing(LfMusicPlayer *self)
{
	g_return_val_if_fail(LF_IS_MUSIC_PLAYER(self), FALSE);

#ifdef LRG_AUDIO_HAS_MIDI_SYNTH
	return self->song != NULL && lrg_midi_synth_is_playing(self->synth);
#else
	return FALSE;
#endif
}

const gchar *
lf_music_player_get_song(LfMusicPlayer *self)
{
	g_return_val_if_fail(LF_IS_MUSIC_PLAYER(self), NULL);

	return self->song;
}

gboolean
lf_music_player_has_stream(LfMusicPlayer *self)
{
	g_return_val_if_fail(LF_IS_MUSIC_PLAYER(self), FALSE);

#ifdef LRG_AUDIO_HAS_MIDI_SYNTH
	return lrg_midi_synth_has_stream(self->synth);
#else
	return FALSE;
#endif
}

gdouble
lf_music_player_get_volume(LfMusicPlayer *self)
{
	g_return_val_if_fail(LF_IS_MUSIC_PLAYER(self), 0.0);

	return self->volume;
}

gdouble
lf_music_player_get_position(LfMusicPlayer *self)
{
	g_return_val_if_fail(LF_IS_MUSIC_PLAYER(self), 0.0);

#ifdef LRG_AUDIO_HAS_MIDI_SYNTH
	return self->song != NULL ? lrg_midi_synth_get_position(self->synth) : 0.0;
#else
	return 0.0;
#endif
}
