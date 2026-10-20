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
#include <math.h>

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
	g_autofree gchar *expanded = NULL;
	guint i;

	g_return_val_if_fail(LF_IS_CONFIG(config), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	g_object_get(config, "audio-soundfont", &configured, NULL);
	if (configured != NULL && configured[0] != '\0') {
		/* a leading ~/ is the home directory; the stored option stays as written */
		expanded = lf_fs_expand_user_path(configured);
		if (g_file_test(expanded, G_FILE_TEST_IS_REGULAR))
			return (gchar *)g_steal_pointer(&expanded);
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		            "audio.soundfont %s does not exist", expanded);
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
	LfVfs        *vfs;              /* replacement songs (lf_dfu_find_song()) */
	gchar        *replacement;      /* the file the song plays from, or NULL */
	gboolean      streamed;         /* an .ogg replacement plays (not the synth) */
	LrgMusicTrack *track;           /* the .ogg on the device, NULL headless */
	gboolean      track_loop;
	gdouble       track_position;   /* headless clock of the .ogg */
	gdouble       track_duration;
	/* M14 (U14.6): MIDI out */
	LrgMidiOutput    *midi_out;     /* owned, nullable */
	LrgMidiSequencer *sequencer;    /* owned while midi_out is set */
	GBytes           *smf;          /* the MIDI song playing (for a move) */
	gboolean          smf_loop;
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
	if (self->track != NULL)
		lrg_music_track_stop(self->track);
	g_clear_object(&self->track);
	g_clear_object(&self->sequencer);
	g_clear_object(&self->midi_out);
	g_clear_pointer(&self->smf, g_bytes_unref);
	g_clear_object(&self->synth);
	g_clear_object(&self->bsa);
	g_clear_object(&self->vfs);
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
	g_free(self->replacement);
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
	g_autofree gchar *configured = NULL;
	g_autoptr(GError) font_error = NULL;
	g_autoptr(LrgMidiOutput) midi_out = NULL;

	g_return_val_if_fail(LF_IS_CONFIG(config), NULL);
	g_return_val_if_fail(LF_IS_VFS(vfs), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	/* 0. MIDI out (only with the device: headless runs stay hermetic) */
	if (open_device) {
		midi_out = lf_music_player_open_midi_output(config, &local);
		if (midi_out == NULL && local != NULL) {
			g_warning("music: %s; playing through the synthesizer", local->message);
			g_clear_error(&local);
		}
	}

	/*
	 * 1. the SoundFont (not needed when MIDI out plays the songs; G7: nor when every
	 * song has an .ogg replacement, which step 2 checks once MIDI.BSA is open).  A
	 * configured SoundFont that is missing is an error at once.
	 */
	soundfont = lf_music_player_find_soundfont(config, midi_out == NULL ? &font_error : &local);
	g_clear_error(&local);
	g_object_get(config, "audio-soundfont", &configured, NULL);
	if (soundfont == NULL && midi_out == NULL && configured != NULL && configured[0] != '\0') {
		g_propagate_error(error, (GError *)g_steal_pointer(&font_error));
		return NULL;
	}

	self = (LfMusicPlayer *)g_object_new(LF_TYPE_MUSIC_PLAYER, NULL);
	self->config = (LfConfig *)g_object_ref(config);
	self->vfs = (LfVfs *)g_object_ref(vfs);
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

	/* a missing SoundFont is fine only when no song needs it */
	if (soundfont == NULL && midi_out == NULL) {
		guint n;

		for (n = 0; n < lf_midi_bsa_get_count(self->bsa); n++) {
			g_autofree gchar *name = NULL;
			g_autofree gchar *replacement = NULL;
			gboolean is_midi;

			name = lf_midi_bsa_get_song_name(self->bsa, n);
			is_midi = FALSE;
			replacement = name != NULL ? lf_dfu_find_song(vfs, name, &is_midi, NULL) : NULL;
			if (replacement == NULL || is_midi) {
				g_propagate_error(error, (GError *)g_steal_pointer(&font_error));
				return NULL;
			}
		}
		g_message("music: no SoundFont, and every song is an .ogg replacement: the synthesizer stays empty");
	}

	/* 3. the synthesizer */
	self->synth = lrg_midi_synth_new(LRG_MIDI_SYNTH_DEFAULT_SAMPLE_RATE);
	if (soundfont != NULL && !lrg_midi_synth_load_soundfont(self->synth, soundfont, &local)) {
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

	if (midi_out != NULL)
		lf_music_player_set_midi_output(self, midi_out);

	g_debug("music: SoundFont %s, %u songs in MIDI.BSA, %s", soundfont != NULL ? soundfont : "(none: MIDI out)",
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

#ifdef LRG_AUDIO_HAS_MIDI_SYNTH
/* stops an .ogg replacement (the synthesizer is stopped separately) */
static void
stop_track(LfMusicPlayer *self)
{
	if (self->track != NULL)
		lrg_music_track_stop(self->track);
	g_clear_object(&self->track);
	self->streamed = FALSE;
	self->track_position = 0.0;
	self->track_duration = 0.0;
}

/* whether MIDI.BSA's own @song loops (TRUE when it has no such song) */
static gboolean
original_loops(
	LfMusicPlayer *self,
	const gchar   *song
){
	g_autoptr(GBytes) smf = NULL;
	g_autoptr(LfSmfInfo) info = NULL;
	gint index;

	index = lf_midi_bsa_find_song(self->bsa, song);
	if (index < 0)
		return TRUE;
	smf = lf_midi_bsa_get_smf(self->bsa, (guint)index, NULL);
	info = smf != NULL ? lf_smf_info_new_from_bytes(smf, NULL) : NULL;
	return info != NULL && lf_smf_info_get_marker_count(info, LF_HMI_LOOP_START_MARKER) > 0;
}

/*
 * play_ogg:
 * Streams an .ogg replacement: validated by its Ogg pages first, then an
 * LrgMusicTrack on the device, or (headless) a clock over its length.
 * FALSE with @error when it does not read.
 */
static gboolean
play_ogg(
	LfMusicPlayer  *self,
	const gchar    *song,
	const gchar    *path,
	GError        **error
){
	g_autoptr(GMappedFile) mapped = NULL;
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(LrgMusicTrack) track = NULL;
	gdouble duration;

	mapped = g_mapped_file_new(path, FALSE, error);
	if (mapped == NULL)
		return FALSE;
	bytes = g_mapped_file_get_bytes(mapped);
	if (!lf_ogg_vorbis_probe(bytes, NULL, NULL, &duration, error))
		return FALSE;
	if (lrg_midi_synth_has_stream(self->synth)) {
		track = lrg_music_track_new_from_file(path, error);
		if (track == NULL)
			return FALSE;
	}

	/* the synthesizer's song fades out, the replacement takes over */
	if (lrg_midi_synth_is_playing(self->synth))
		lrg_midi_synth_stop(self->synth, LF_MUSIC_PLAYER_CROSSFADE);
	if (self->sequencer != NULL)
		lrg_midi_sequencer_stop(self->sequencer);
	g_clear_pointer(&self->smf, g_bytes_unref);
	stop_track(self);
	self->streamed = TRUE;
	self->track_loop = original_loops(self, song);
	self->track_duration = duration;
	self->track_position = 0.0;
	if (track != NULL) {
		lrg_music_track_set_looping(track, self->track_loop);
		lrg_music_track_set_volume(track, (gfloat)self->volume);
		lrg_music_track_set_fade_in(track, (gfloat)LF_MUSIC_PLAYER_CROSSFADE);
		lrg_music_track_play(track);
		self->track = g_steal_pointer(&track);
	}
	return TRUE;
}

/* the SMF of a .mid replacement; FALSE with @error when it is no MIDI file */
static GBytes *
read_midi(
	const gchar  *path,
	GError      **error
){
	g_autoptr(LfSmfInfo) info = NULL;
	gchar *contents;
	gsize length;
	GBytes *bytes;

	if (!g_file_get_contents(path, &contents, &length, error))
		return NULL;
	bytes = g_bytes_new_take(contents, length);
	info = lf_smf_info_new_from_bytes(bytes, error);
	if (info == NULL) {
		g_bytes_unref(bytes);
		return NULL;
	}
	return bytes;
}
#endif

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
	g_autofree gchar *path = NULL;
	const gchar *owner;
	gboolean is_midi;
	gboolean loop;
	gint index;

	g_return_val_if_fail(LF_IS_MUSIC_PLAYER(self), FALSE);
	g_return_val_if_fail(song != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (g_strcmp0(self->song, song) == 0 && lf_music_player_is_playing(self))
		return TRUE;

	/* --- a pack's or mod's replacement (DaggerfallSongPlayer.Play) --- */
	owner = NULL;
	is_midi = FALSE;
	path = lf_dfu_find_song(self->vfs, song, &is_midi, &owner);
	if (path != NULL && !is_midi) {
		if (play_ogg(self, song, path, &local)) {
			g_free(self->song);
			self->song = g_strdup(song);
			g_free(self->replacement);
			self->replacement = g_strdup(path);
			self->reported = FALSE;
			g_debug("music: playing %s from %s (%s)", song, path, owner != NULL ? owner : "?");
			return TRUE;
		}
		g_warning("music: replacement %s (from %s): %s; playing the original", path,
		          owner != NULL ? owner : "?", local->message);
		g_clear_error(&local);
		g_clear_pointer(&path, g_free);
	} else if (path != NULL) {
		smf = read_midi(path, &local);
		if (smf == NULL) {
			g_warning("music: replacement %s (from %s): %s; playing the original", path,
			          owner != NULL ? owner : "?", local->message);
			g_clear_error(&local);
			g_clear_pointer(&path, g_free);
		}
	}

	/* --- the HMI record, converted --- */
	if (smf == NULL) {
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
	}

	/* songs with loop markers loop there; others play once */
	info = lf_smf_info_new_from_bytes(smf, NULL);
	loop = info != NULL && lf_smf_info_get_marker_count(info, LF_HMI_LOOP_START_MARKER) > 0;

	stop_track(self);
	if (self->sequencer != NULL) {
		/* M14 (U14.6): MIDI out plays the song, no crossfade */
		if (!lrg_midi_sequencer_play(self->sequencer, smf, loop, &local)) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "song %s: %s", song, local->message);
			return FALSE;
		}
	} else if (!lrg_midi_synth_play(self->synth, smf, loop,
	                                lrg_midi_synth_is_playing(self->synth) ? LF_MUSIC_PLAYER_CROSSFADE : 0.0,
	                                &local)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "song %s: %s", song, local->message);
		return FALSE;
	}
	g_clear_pointer(&self->smf, g_bytes_unref);
	self->smf = g_bytes_ref(smf);
	self->smf_loop = loop;

	g_free(self->song);
	self->song = g_strdup(song);
	g_free(self->replacement);
	self->replacement = g_steal_pointer(&path);
	self->reported = FALSE;
	g_debug("music: playing %s%s%s%s", song, loop ? " (looped)" : "",
	        self->replacement != NULL ? " from " : "",
	        self->replacement != NULL ? self->replacement : "");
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
	if (self->sequencer != NULL)
		lrg_midi_sequencer_stop(self->sequencer);
	g_clear_pointer(&self->smf, g_bytes_unref);
	stop_track(self);
	g_clear_pointer(&self->replacement, g_free);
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

	/* 1b. MIDI out: the sequencer's clock and volume */
	if (self->sequencer != NULL) {
		lrg_midi_sequencer_set_volume(self->sequencer, (gfloat)self->volume);
		if (delta > 0.0)
			lrg_midi_sequencer_advance(self->sequencer, delta);
	}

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

	/* 2b. an .ogg replacement: the track, or its headless clock */
	if (self->streamed) {
		if (self->track != NULL) {
			lrg_music_track_set_volume(self->track, (gfloat)self->volume);
			lrg_music_track_update(self->track);
		} else if (delta > 0.0) {
			self->track_position += delta;
			if (self->track_loop && self->track_duration > 0.0)
				self->track_position = fmod(self->track_position, self->track_duration);
		}
	}

	/* 3. the end of a song that does not loop */
	if (self->song != NULL && !self->reported &&
	    (self->streamed ? !lf_music_player_is_playing(self) :
	     self->sequencer != NULL ? lrg_midi_sequencer_is_finished(self->sequencer) :
	     lrg_midi_synth_is_finished(self->synth))) {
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
	if (self->song != NULL && self->streamed) {
		if (self->track != NULL)
			return lrg_music_track_is_playing(self->track);
		return self->track_loop || self->track_position < self->track_duration;
	}
	if (self->sequencer != NULL)
		return self->song != NULL && lrg_midi_sequencer_is_playing(self->sequencer);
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
	if (self->song != NULL && self->streamed)
		return self->track != NULL ? (gdouble)lrg_music_track_get_position(self->track)
		                           : self->track_position;
	if (self->sequencer != NULL)
		return self->song != NULL ? lrg_midi_sequencer_get_position(self->sequencer) : 0.0;
	return self->song != NULL ? lrg_midi_synth_get_position(self->synth) : 0.0;
#else
	return 0.0;
#endif
}

const gchar *
lf_music_player_get_replacement(LfMusicPlayer *self)
{
	g_return_val_if_fail(LF_IS_MUSIC_PLAYER(self), NULL);

#ifdef LRG_AUDIO_HAS_MIDI_SYNTH
	return self->song != NULL ? self->replacement : NULL;
#else
	return NULL;
#endif
}

/* ------------------------------------------------------------------ */
/* M14 (U14.6): MIDI out                                                */

LrgMidiOutput *
lf_music_player_open_midi_output(
	LfConfig  *config,
	GError   **error
){
	g_autofree gchar *port = NULL;
	g_autoptr(GError) local = NULL;
	LrgMidiOutputAlsa *alsa;

	g_return_val_if_fail(LF_IS_CONFIG(config), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	g_object_get(config, "audio-midi-out", &port, NULL);
	if (port == NULL || port[0] == '\0')
		return NULL;
	if (!lrg_midi_output_alsa_is_available()) {
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED,
		            "audio.midi-out %s: libregnum was built without ALSA (Fedora: alsa-lib-devel)", port);
		return NULL;
	}
	alsa = lrg_midi_output_alsa_new(port, &local);
	if (alsa == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "audio.midi-out %s: %s", port, local->message);
		return NULL;
	}
	g_debug("music: MIDI out to ALSA port %s", lrg_midi_output_alsa_get_destination(alsa));
	return LRG_MIDI_OUTPUT(alsa);
}

/*
 * lf_music_player_set_midi_output:
 * The synthesizer's song stops at once (a crossfade into another device
 * is not possible); the MIDI song playing starts again on the new path.
 */
void
lf_music_player_set_midi_output(
	LfMusicPlayer *self,
	LrgMidiOutput *output
){
#ifdef LRG_AUDIO_HAS_MIDI_SYNTH
	g_autoptr(GError) error = NULL;

	g_return_if_fail(LF_IS_MUSIC_PLAYER(self));
	g_return_if_fail(output == NULL || LRG_IS_MIDI_OUTPUT(output));

	if (output == self->midi_out)
		return;
	if (self->sequencer != NULL)
		lrg_midi_sequencer_stop(self->sequencer);
	g_clear_object(&self->sequencer);
	g_clear_object(&self->midi_out);
	if (self->synth != NULL && lrg_midi_synth_is_playing(self->synth))
		lrg_midi_synth_stop(self->synth, 0.0);
	if (output != NULL) {
		self->midi_out = (LrgMidiOutput *)g_object_ref(output);
		self->sequencer = lrg_midi_sequencer_new(output);
		lrg_midi_sequencer_set_lookahead(self->sequencer, LF_MUSIC_PLAYER_MIDI_LOOKAHEAD);
		lrg_midi_sequencer_set_volume(self->sequencer, (gfloat)self->volume);
	}

	/* the MIDI song moves over */
	if (self->smf != NULL && !self->streamed) {
		gboolean ok;

		if (self->sequencer != NULL)
			ok = lrg_midi_sequencer_play(self->sequencer, self->smf, self->smf_loop, &error);
		else
			ok = lrg_midi_synth_play(self->synth, self->smf, self->smf_loop, 0.0, &error);
		if (!ok)
			g_warning("music: %s: %s", self->song != NULL ? self->song : "song", error->message);
		self->reported = FALSE;
	}
#else
	g_return_if_fail(LF_IS_MUSIC_PLAYER(self));
	(void)output;
#endif
}

LrgMidiOutput *
lf_music_player_get_midi_output(LfMusicPlayer *self)
{
	g_return_val_if_fail(LF_IS_MUSIC_PLAYER(self), NULL);

#ifdef LRG_AUDIO_HAS_MIDI_SYNTH
	return self->midi_out;
#else
	return NULL;
#endif
}
