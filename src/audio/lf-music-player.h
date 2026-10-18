/*
 * lf-music-player.h - plays the song manager's MIDI.BSA songs
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M4 contract (U4.0); implemented by U4.4 (m4-music): HMI songs of
 * MIDI.BSA converted to SMF (lf_midi_bsa_get_smf()) and synthesized
 * through a SoundFont by libregnum's LrgMidiSynth (upstream, on a
 * vendored unmodified TinySoundFont (MIT) / TinyMidiLoader (zlib)).
 * Presentation only: the game creates it at window start-up; without a
 * SoundFont or MIDI.BSA it cannot be created (the game stays silent),
 * without an audio device it renders headless.
 * See docs/design/m4-contract.org and docs/audio/music.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_MUSIC_PLAYER_H
#define LF_MUSIC_PLAYER_H

#include <glib-object.h>
#include <libregnum.h>

#include "lf-types.h"
#include "config/lf-config.h"
#include "vfs/lf-vfs.h"
#include "audio/lf-music.h"

G_BEGIN_DECLS

/**
 * LF_MUSIC_PLAYER_CROSSFADE:
 *
 * Seconds one song fades into the next when the playlist changes.
 */
#define LF_MUSIC_PLAYER_CROSSFADE (1.5)

/**
 * lf_music_player_get_soundfont_candidates:
 *
 * The SoundFonts tried when `audio.soundfont` is unset, in order:
 * `/usr/share/soundfonts/default.sf2`,
 * `/usr/share/soundfonts/FluidR3_GM.sf2`,
 * `/usr/share/sounds/sf2/FluidR3_GM.sf2` (Fedora: fluid-soundfont-gm).
 *
 * Returns: (transfer none) (array zero-terminated=1): the paths
 */
const gchar * const *
lf_music_player_get_soundfont_candidates(void);

/**
 * lf_music_player_find_soundfont:
 * @config: the configuration (`audio.soundfont`)
 * @error: return location for a #GError
 *
 * The SoundFont to use: `audio.soundfont` when set (it must exist: a set
 * but missing file is an error, never a silent fallback), otherwise the
 * first existing lf_music_player_get_soundfont_candidates() entry.
 *
 * Returns: (transfer full) (nullable): the path, or %NULL with
 *   %LF_ERROR_NOT_FOUND (callers warn once and keep the music off)
 */
gchar *
lf_music_player_find_soundfont(
	LfConfig  *config,
	GError   **error
);

#define LF_TYPE_MUSIC_PLAYER (lf_music_player_get_type())
G_DECLARE_FINAL_TYPE(LfMusicPlayer, lf_music_player, LF, MUSIC_PLAYER, GObject)

/**
 * lf_music_player_new:
 * @config: the configuration (`audio.music-volume`, `audio.master-volume`,
 *   `audio.soundfont`)
 * @vfs: the data files (MIDI.BSA)
 * @error: return location for a #GError
 *
 * Opens MIDI.BSA and loads the SoundFont (lf_music_player_find_soundfont())
 * into an LrgMidiSynth, and streams it to the audio device of the
 * running game: lf_music_player_new_full() with @open_device %TRUE.
 * (U4.4)
 *
 * Returns: (transfer full) (nullable): the player, or %NULL with
 *   %LF_ERROR_NOT_FOUND (no MIDI.BSA, no SoundFont),
 *   %LF_ERROR_INVALID_DATA (an unreadable SoundFont or MIDI.BSA) or
 *   %LF_ERROR_UNSUPPORTED (libregnum without LrgMidiSynth)
 */
LfMusicPlayer *
lf_music_player_new(
	LfConfig  *config,
	LfVfs     *vfs,
	GError   **error
);

/**
 * lf_music_player_new_full:
 * @config: the configuration (`audio.music-volume`, `audio.master-volume`,
 *   `audio.soundfont`)
 * @vfs: the data files (MIDI.BSA)
 * @open_device: stream to the audio device (when it is open); %FALSE
 *   renders headless: lf_music_player_update() then advances the
 *   synthesizer by @delta itself and discards the samples, so song ends
 *   are still reported (tests, recordings)
 * @error: return location for a #GError
 *
 * As lf_music_player_new(); a device that is not ready also falls back
 * to headless rendering.
 *
 * Returns: (transfer full) (nullable): the player, or %NULL with the
 *   errors of lf_music_player_new()
 */
LfMusicPlayer *
lf_music_player_new_full(
	LfConfig  *config,
	LfVfs     *vfs,
	gboolean   open_device,
	GError   **error
);

/**
 * lf_music_player_has_stream:
 * @self: an #LfMusicPlayer
 *
 * Returns: whether the music reaches the audio device (%FALSE when it
 *   renders headless)
 */
gboolean
lf_music_player_has_stream(LfMusicPlayer *self);

/**
 * lf_music_player_get_volume:
 * @self: an #LfMusicPlayer
 *
 * Returns: the volume of the last lf_music_player_update():
 *   `audio.music-volume` x `audio.master-volume`
 */
gdouble
lf_music_player_get_volume(LfMusicPlayer *self);

/**
 * lf_music_player_get_position:
 * @self: an #LfMusicPlayer
 *
 * Returns: seconds into the song playing (wrapping with its loop), 0
 *   without one
 */
gdouble
lf_music_player_get_position(LfMusicPlayer *self);

/**
 * lf_music_player_attach:
 * @self: an #LfMusicPlayer
 * @music: (nullable): the song manager to follow (#LfMusic::song-changed),
 *   %NULL detaches
 * @session: (nullable): the session reported to lf_music_song_finished()
 *
 * Plays whatever @music asks for from now on (its current song at once).
 * (U4.4)
 */
void
lf_music_player_attach(
	LfMusicPlayer *self,
	LfMusic       *music,
	LfSession     *session
);

/**
 * lf_music_player_play:
 * @self: an #LfMusicPlayer
 * @song: a MIDI.BSA file name (e.g. "16.HMI")
 * @error: return location for a #GError
 *
 * Plays a pack's or mod's replacement when one exists
 * (lf_dfu_find_song()): `Sound/song_<name>.ogg` streamed through
 * libregnum's LrgMusicTrack (headless: timed from the file's length),
 * or `Sound/song_<name>.mid` through the synthesizer; a replacement that
 * does not read is a warning and the original plays.  A replacement
 * loops when the original song does (or when MIDI.BSA lacks it).
 * Otherwise converts the song (lf_midi_bsa_get_smf()) and plays it, looping
 * between its loopStart/loopEnd markers when it has them (a song
 * without them plays once and is reported finished), crossfading over
 * %LF_MUSIC_PLAYER_CROSSFADE from the song playing.  Playing the song
 * that already plays changes nothing.  (U4.4)
 *
 * Returns: %TRUE when it plays; %FALSE with %LF_ERROR_NOT_FOUND (no
 *   such song in MIDI.BSA) or %LF_ERROR_INVALID_DATA (a song that does
 *   not convert or play)
 */
gboolean
lf_music_player_play(
	LfMusicPlayer  *self,
	const gchar    *song,
	GError        **error
);

/**
 * lf_music_player_stop:
 * @self: an #LfMusicPlayer
 *
 * Fades the music out over %LF_MUSIC_PLAYER_CROSSFADE.  (U4.4)
 */
void
lf_music_player_stop(LfMusicPlayer *self);

/**
 * lf_music_player_update:
 * @self: an #LfMusicPlayer
 * @delta: real seconds since the last frame
 *
 * Per presented frame: follows volume changes (`audio.music-volume` x
 * `audio.master-volume`, ramped by the synthesizer), feeds the stream
 * (headless: renders @delta seconds), and reports the end of a song
 * that does not loop to the attached song manager
 * (lf_music_song_finished()), once per song.  (U4.4)
 */
void
lf_music_player_update(
	LfMusicPlayer *self,
	gdouble        delta
);

/**
 * lf_music_player_is_playing:
 * @self: an #LfMusicPlayer
 *
 * Returns: whether a song plays
 */
gboolean
lf_music_player_is_playing(LfMusicPlayer *self);

/**
 * lf_music_player_get_replacement:
 * @self: an #LfMusicPlayer
 *
 * Returns: (transfer none) (nullable): the replacement file the current
 *   song plays from, %NULL when it is MIDI.BSA's own
 */
const gchar *
lf_music_player_get_replacement(LfMusicPlayer *self);

/**
 * lf_music_player_get_song:
 * @self: an #LfMusicPlayer
 *
 * Returns: (transfer none) (nullable): the song playing
 */
const gchar *
lf_music_player_get_song(LfMusicPlayer *self);

/* ------------------------------------------------------------------ */
/* M14 (U14.6): MIDI out                                                */

/**
 * LF_MUSIC_PLAYER_MIDI_LOOKAHEAD:
 *
 * Seconds of the song handed to a MIDI output ahead of time (the ALSA
 * output schedules them on its own queue, so a slow frame never delays
 * a note).
 */
#define LF_MUSIC_PLAYER_MIDI_LOOKAHEAD (0.1)

/**
 * lf_music_player_open_midi_output: (skip)
 * @config: the configuration (`audio.midi-out`)
 * @error: return location for a #GError
 *
 * The system MIDI port `audio.midi-out` names: unset or empty (the
 * default) is the internal synthesizer, "auto" the first port that
 * accepts output, otherwise an ALSA sequencer port ("128:0", a client
 * name).  Built against a libregnum without ALSA (Fedora:
 * alsa-lib-devel) a set option fails with %LF_ERROR_UNSUPPORTED.
 *
 * Returns: (transfer full) (nullable): the output; %NULL without @error
 *   when the option is unset, %NULL with @error when the port cannot be
 *   opened
 */
LrgMidiOutput *
lf_music_player_open_midi_output(
	LfConfig  *config,
	GError   **error
);

/**
 * lf_music_player_set_midi_output: (skip)
 * @self: an #LfMusicPlayer
 * @output: (nullable): where the MIDI songs go instead of the internal
 *   synthesizer, %NULL for the synthesizer again
 *
 * The music then plays through an #LrgMidiSequencer into @output (no
 * crossfades: a new song silences the old one; the volume scales each
 * channel's CC 7).  A MIDI song playing moves over at once and starts
 * again; .ogg replacements keep playing on the device.
 * lf_music_player_new_full() sets the output of `audio.midi-out` when it
 * opens the device.
 */
void
lf_music_player_set_midi_output(
	LfMusicPlayer *self,
	LrgMidiOutput *output
);

/**
 * lf_music_player_get_midi_output: (skip)
 * @self: an #LfMusicPlayer
 *
 * Returns: (transfer none) (nullable): the MIDI output, %NULL while the
 *   internal synthesizer plays
 */
LrgMidiOutput *
lf_music_player_get_midi_output(LfMusicPlayer *self);

G_END_DECLS

#endif /* LF_MUSIC_PLAYER_H */
