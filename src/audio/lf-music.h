/*
 * lf-music.h - the song manager: which MIDI.BSA song plays where
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M4 contract (U4.0); implemented by U4.5 (m4-music), porting Daggerfall
 * Unity's SongManager context rules (MIT): dungeon, town, wilderness,
 * night, weather, shops, taverns, temples, guilds, palaces, castles.
 * The playlists (song file names of MIDI.BSA, numbers and names only)
 * live in data/tables/music.yaml.  GPU- and audio-free: the decisions
 * run headless; #LfMusicPlayer plays them.  See
 * docs/design/m4-contract.org and docs/audio/music.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_MUSIC_H
#define LF_MUSIC_H

#include <glib-object.h>

#include "lf-types.h"
#include "lf-enums.h"
#include "config/lf-config.h"
#include "hooks/lf-hook-bus.h"

G_BEGIN_DECLS

/**
 * LF_MUSIC_CHECK_INTERVAL:
 *
 * Simulated seconds between two context checks (Daggerfall Unity's
 * SongManager polls the player's environment about once a second).
 */
#define LF_MUSIC_CHECK_INTERVAL (1.0)

#define LF_TYPE_MUSIC (lf_music_get_type())
G_DECLARE_FINAL_TYPE(LfMusic, lf_music, LF, MUSIC, GObject)

/**
 * lf_music_new:
 * @config: the configuration (`audio.music-enabled`,
 *   `audio.alternate-music`)
 * @hooks: the hook bus (%LF_HOOK_MUSIC_CHANGED)
 * @tables: (nullable): the tables holding `music.yaml`; %NULL or a
 *   missing table leaves every playlist empty (no music)
 *
 * The session's song manager (lf_session_get_music()).
 *
 * Returns: (transfer full): a new #LfMusic playing nothing
 */
LfMusic *
lf_music_new(
	LfConfig  *config,
	LfHookBus *hooks,
	LfTables  *tables
);

/**
 * lf_music_get_environment:
 * @session: a session
 *
 * Where the player is, as SongManager.UpdatePlayerMusicEnvironment sees
 * it: the space (dungeon interior, building interior by building type
 * and temple alignment, exterior inside or outside a location's area,
 * graveyards and dungeon locations).  (U4.5)
 *
 * Returns: the environment (%LF_MUSIC_ENVIRONMENT_WILDERNESS without a
 *   space)
 */
LfMusicEnvironment
lf_music_get_environment(LfSession *session);

/**
 * lf_music_select_playlist:
 * @environment: where the player is
 * @weather: the weather
 * @night: whether it is night (lf_world_time_is_night())
 * @dungeon_exterior_is_night: Daggerfall Unity's rule that dungeon
 *   locations and graveyards play the night list by day too
 *
 * SongManager.SelectCurrentPlaylist: the playlist for a context.  Pure.
 * (U4.5)
 *
 * Returns: the playlist
 */
LfMusicPlaylist
lf_music_select_playlist(
	LfMusicEnvironment environment,
	LfMusicWeather     weather,
	gboolean           night,
	gboolean           dungeon_exterior_is_night
);

/**
 * lf_music_get_playlist_songs:
 * @self: an #LfMusic
 * @playlist: a playlist
 * @alternate: the `audio.alternate-music` lists
 *
 * Returns: (transfer none) (array zero-terminated=1) (nullable): the
 *   song file names of MIDI.BSA (e.g. "16.HMI") of @playlist from
 *   `music.yaml`, %NULL for an empty list  (U4.5)
 */
const gchar * const *
lf_music_get_playlist_songs(
	LfMusic         *self,
	LfMusicPlaylist  playlist,
	gboolean         alternate
);

/**
 * lf_music_update:
 * @self: an #LfMusic
 * @session: the session
 * @dt: simulated seconds of this tick
 *
 * Every %LF_MUSIC_CHECK_INTERVAL (the first call checks at once): the
 * environment, weather and time of day select a playlist; a new
 * playlist (or a flipped `audio.alternate-music`) picks a song, and so
 * do a new game day and a new location with the same playlist (DFU's
 * new song per day and per dungeon).  A song is drawn from the session's
 * #LfRandom, never the one playing when the list has another; each
 * change emits %LF_HOOK_MUSIC_CHANGED, then #LfMusic::song-changed.
 * `audio.music-enabled` off, or no space yet, selects
 * %LF_MUSIC_PLAYLIST_NONE (the song becomes %NULL).  The session calls
 * it every tick.  (U4.5)
 */
void
lf_music_update(
	LfMusic   *self,
	LfSession *session,
	gdouble    dt
);

/**
 * lf_music_song_finished:
 * @self: an #LfMusic
 * @session: the session (its random source)
 *
 * The player reports that a song which does not loop ended: the next
 * song of the playlist is picked as lf_music_update() picks one.
 * (U4.5)
 */
void
lf_music_song_finished(
	LfMusic   *self,
	LfSession *session
);

/**
 * lf_music_get_playlist:
 * @self: an #LfMusic
 *
 * Returns: the current playlist
 */
LfMusicPlaylist
lf_music_get_playlist(LfMusic *self);

/**
 * lf_music_get_song:
 * @self: an #LfMusic
 *
 * Returns: (transfer none) (nullable): the current song's MIDI.BSA file
 *   name, %NULL when nothing plays
 */
const gchar *
lf_music_get_song(LfMusic *self);

/**
 * lf_music_play_song:
 * @self: an #LfMusic
 * @name: (nullable): a MIDI.BSA file name, or %NULL to stop
 *
 * Plays @name now, whatever the playlist would have drawn. The
 * music-changed hook and the song-changed signal both fire.
 */
void
lf_music_play_song(
	LfMusic     *self,
	const gchar *name
);

/**
 * lf_music_get_current_environment:
 * @self: an #LfMusic
 *
 * Returns: the environment of the last check
 */
LfMusicEnvironment
lf_music_get_current_environment(LfMusic *self);

/**
 * LfMusic::song-changed:
 * @music: the #LfMusic
 * @song: (nullable): the song's MIDI.BSA file name, %NULL to stop
 * @playlist: the #LfMusicPlaylist it came from
 *
 * The song manager wants another song (after %LF_HOOK_MUSIC_CHANGED);
 * #LfMusicPlayer follows it.
 */

G_END_DECLS

#endif /* LF_MUSIC_H */
