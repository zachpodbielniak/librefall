/*
 * lf-script-api-music.c - lf.music.*: the song manager and the ambience
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One area module of the lf.* script API (M4, U4.5), bound as the nested
 * table lf.music and as the flat names lf_music_*.  Everything reads the
 * session the API learnt from world-ready (or the mod host):
 *
 *   environment()     where the song manager thinks the player is
 *                     (LfMusicEnvironment nick: "dungeon-interior",
 *                     "city", "tavern" ...) as of its last check
 *   playlist()        the current playlist (LfMusicPlaylist nick,
 *                     "none" when no music plays)
 *   song()            the current song's MIDI.BSA name ("DUNGEON5.HMI"),
 *                     nil without one
 *   ambient_preset()  the ambient sound preset (LfAmbientPreset nick)
 *   ambient_played()  ambient clips requested so far
 *
 * All of it is simulation state, so headless scripts see the same
 * values a windowed run would; whether a song is audible is the
 * presentation's business (LfMusicPlayer).
 */

#include "librefall.h"
#include "scripting/lf-script-api-private.h"

/* the session's song manager, or an error before there is a session */
static LfMusic *
require_music(
	gpointer      user_data,
	const gchar  *name,
	guint         n_args,
	GError      **error
){
	LfSession *session;

	if (!lf_script_check_arity(name, n_args, 0, 0, error))
		return NULL;
	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), name, error);
	if (session == NULL)
		return NULL;
	return lf_session_get_music(session);
}

/* the session's ambience, or an error before there is a session */
static LfAmbience *
require_ambience(
	gpointer      user_data,
	const gchar  *name,
	guint         n_args,
	GError      **error
){
	LfSession *session;

	if (!lf_script_check_arity(name, n_args, 0, 0, error))
		return NULL;
	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), name, error);
	if (session == NULL)
		return NULL;
	return lf_session_get_ambience(session);
}

static gboolean
host_music_environment(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfMusic *music;

	(void)scripting;
	(void)args;
	music = require_music(user_data, "lf.music.environment", n_args, error);
	if (music == NULL)
		return FALSE;
	lf_script_return_string(return_value,
		lf_enum_to_nick(LF_TYPE_MUSIC_ENVIRONMENT,
		                (gint)lf_music_get_current_environment(music)));
	return TRUE;
}

static gboolean
host_music_playlist(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfMusic *music;

	(void)scripting;
	(void)args;
	music = require_music(user_data, "lf.music.playlist", n_args, error);
	if (music == NULL)
		return FALSE;
	lf_script_return_string(return_value,
		lf_enum_to_nick(LF_TYPE_MUSIC_PLAYLIST, (gint)lf_music_get_playlist(music)));
	return TRUE;
}

static gboolean
host_music_song(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfMusic *music;

	(void)scripting;
	(void)args;
	music = require_music(user_data, "lf.music.song", n_args, error);
	if (music == NULL)
		return FALSE;
	/* nil without a song */
	lf_script_return_string(return_value, lf_music_get_song(music));
	return TRUE;
}

static gboolean
host_music_ambient_preset(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfAmbience *ambience;

	(void)scripting;
	(void)args;
	ambience = require_ambience(user_data, "lf.music.ambient_preset", n_args, error);
	if (ambience == NULL)
		return FALSE;
	lf_script_return_string(return_value,
		lf_enum_to_nick(LF_TYPE_AMBIENT_PRESET, (gint)lf_ambience_get_preset(ambience)));
	return TRUE;
}

static gboolean
host_music_ambient_played(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfAmbience *ambience;

	(void)scripting;
	(void)args;
	ambience = require_ambience(user_data, "lf.music.ambient_played", n_args, error);
	if (ambience == NULL)
		return FALSE;
	lf_script_return_int(return_value, (gint64)lf_ambience_get_played_count(ambience));
	return TRUE;
}

const LfHostFunction lf_script_api_music_functions[] = {
	{ "lf_music_environment", host_music_environment },
	{ "lf_music_playlist", host_music_playlist },
	{ "lf_music_song", host_music_song },
	{ "lf_music_ambient_preset", host_music_ambient_preset },
	{ "lf_music_ambient_played", host_music_ambient_played },
	{ NULL, NULL }
};
