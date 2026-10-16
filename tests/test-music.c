/*
 * test-music.c - the song manager, the ambience and the music player
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hermetic tests of U4.4 / U4.5 (m4-music):
 *
 *   - lf_music_select_playlist(): DFU SongManager.AssignPlaylist for
 *     every environment, weather and time of day;
 *   - the playlists of data/tables/music.yaml (built in) and of a
 *     custom table, alternate lists, missing tables;
 *   - LfMusic in a synthetic session: the environment outside (location
 *     rectangle or wilderness), in the fixture dungeon and in its tavern;
 *     the music-changed hook and song-changed signal; the check
 *     interval; audio.music-enabled; song_finished never repeating the
 *     song; determinism for one seed;
 *   - LfAmbience: presets by space and time, random waits, clips of the
 *     preset requested through LfSession::sound a few metres away;
 *   - LfMusicPlayer (with libregnum's LrgMidiSynth): rendering headless
 *     from a synthetic SoundFont and MIDI.BSA, errors, volume, following
 *     the song manager and reporting songs that end;
 *   - lf.music.* from a Lua script.
 *
 * No audio device is opened: the player renders headless.
 */

#include <librefall.h>
#include <libregnum.h>
#include <glib/gstdio.h>

#include <math.h>
#include <string.h>

#include "fixtures/lf-test-session.h"
#include "fixtures/lf-test-world.h"
#include "fixtures/lf-test-m4.h"

/* =========================================================================
 * Helpers
 * ========================================================================= */

typedef struct {
	LfTsWorld  world;
	LfSession *session;
	GPtrArray *hook_songs;   /* "playlist|song|environment" per music-changed */
	guint      signals;
	GArray    *sounds;       /* Sound */
} Fixture;

typedef struct {
	gint     clip;
	gboolean positional;
	gfloat   position[3];
	gfloat   player[3];     /* the player's feet when it was requested */
} Sound;

static gboolean
on_music_hook(
	LfHookEvent *event,
	gpointer     user_data
){
	Fixture *f;
	const gchar *song;

	f = user_data;
	song = lf_hook_event_has_field(event, "song") ? lf_hook_event_get_string(event, "song") : "-";
	g_ptr_array_add(f->hook_songs, g_strdup_printf("%s|%s|%s",
		lf_hook_event_get_string(event, "playlist"), song,
		lf_hook_event_get_string(event, "environment")));
	return FALSE;
}

static void
on_song_changed(
	LfMusic         *music,
	const gchar     *song,
	LfMusicPlaylist  playlist,
	gpointer         user_data
){
	Fixture *f;

	f = user_data;
	(void)music;
	(void)song;
	(void)playlist;
	f->signals++;
}

static void
on_sound(
	LfSession *session,
	gint       clip,
	gboolean   positional,
	gdouble    x,
	gdouble    y,
	gdouble    z,
	gdouble    volume,
	gpointer   user_data
){
	Fixture *f;
	Sound sound;

	f = user_data;
	(void)volume;
	sound.clip = clip;
	sound.positional = positional;
	sound.position[0] = (gfloat)x;
	sound.position[1] = (gfloat)y;
	sound.position[2] = (gfloat)z;
	lf_session_get_player_position(session, sound.player);
	g_array_append_val(f->sounds, sound);
}

static void
fixture_setup(
	Fixture       *f,
	gconstpointer  data
){
	(void)data;
	lf_ts_world_setup(&f->world);
	/*
	 * The weather rolls from its own stream; left on, a rainy day picks
	 * the rain playlist and ambience.  These cases check the place and
	 * the time of day, so the sky stays clear (the weather playlists are
	 * checked in the pure rules above).
	 */
	g_object_set(f->world.config, "world-weather", FALSE, NULL);
	f->session = lf_ts_world_new_session(&f->world);
	f->hook_songs = g_ptr_array_new_with_free_func(g_free);
	f->sounds = g_array_new(FALSE, FALSE, sizeof(Sound));
	f->signals = 0;
	lf_hook_bus_connect(f->world.hooks, LF_HOOK_MUSIC_CHANGED, on_music_hook, f, NULL, 0);
	g_signal_connect(lf_session_get_music(f->session), "song-changed",
	                 G_CALLBACK(on_song_changed), f);
	g_signal_connect(f->session, "sound", G_CALLBACK(on_sound), f);
}

/*
 * use_spaces_world:
 * Rewrites the fixture's ARENA2 with building interiors (every RMB block
 * is lf_tb_rmb_interior(): building 1 is a tavern) and starts over with
 * a new session on it.
 */
static void
use_spaces_world(Fixture *f)
{
	g_free(lf_tl_make_spaces_world(f->world.root));
	g_clear_object(&f->session);
	f->session = lf_ts_world_new_session(&f->world);
	g_signal_connect(lf_session_get_music(f->session), "song-changed",
	                 G_CALLBACK(on_song_changed), f);
	g_signal_connect(f->session, "sound", G_CALLBACK(on_sound), f);
}

static void
fixture_teardown(
	Fixture       *f,
	gconstpointer  data
){
	(void)data;
	g_clear_object(&f->session);
	g_ptr_array_unref(f->hook_songs);
	g_array_unref(f->sounds);
	lf_ts_world_teardown(&f->world);
}

/* starts the new game at @x, @y (the dungeon cell starts inside) */
static void
start_game(
	Fixture  *f,
	gint      x,
	gint      y,
	gboolean  in_dungeon
){
	g_autoptr(LfNewGameOptions) options = NULL;
	g_autoptr(GError) error = NULL;

	options = lf_new_game_options_new_from_config(f->world.config);
	options->cell_x = x;
	options->cell_y = y;
	options->in_dungeon = in_dungeon;
	g_assert_true(lf_new_game_start(f->session, options, &error));
	g_assert_no_error(error);
}

/* @seconds of simulated time in 1/60 s ticks */
static void
step(
	LfSession *session,
	gdouble    seconds
){
	guint ticks;
	guint i;

	ticks = (guint)(seconds * 60.0 + 0.5);
	for (i = 0; i < ticks; i++)
		lf_session_step(session, 1.0 / 60.0);
}

static gboolean
strv_has(
	const gchar * const *strv,
	const gchar         *value
){
	return strv != NULL && value != NULL && g_strv_contains(strv, value);
}

/* a music table whose lists name the fixture's MIDI.BSA songs */
static LfTables *
fixture_tables(void)
{
	g_autoptr(GError) error = NULL;
	LfTables *tables;

	tables = lf_tables_new();
	g_assert_true(lf_tables_load_data(tables, "music",
		"provenance:\n"
		"  source: \"test-music.c\"\n"
		"  license: \"AGPL-3.0-or-later\"\n"
		"data:\n"
		"  guilds: { mages-guild: 40, fighters-guild: 41 }\n"
		"  temples:\n"
		"    - { temple: 82, god: 21, alignment: good }\n"
		"  playlists:\n"
		"    sunny: [\"00.HMI\", \"01.HMI\", \"02.HMI\"]\n"
		"    night: [\"03.HMI\"]\n"
		"    dungeon: [\"00.HMI\", \"01.HMI\"]\n"
		"    tavern: [\"02.HMI\", \"02.HMI\", \"03.HMI\"]\n"
		"  alternate:\n"
		"    sunny: [\"03.HMI\"]\n", &error));
	g_assert_no_error(error);
	return tables;
}

/* =========================================================================
 * lf_music_select_playlist (pure)
 * ========================================================================= */

static void
test_select_playlist(void)
{
	static const struct {
		LfMusicEnvironment environment;
		LfMusicPlaylist    playlist;
	} fixed[] = {
		{ LF_MUSIC_ENVIRONMENT_CASTLE, LF_MUSIC_PLAYLIST_CASTLE },
		{ LF_MUSIC_ENVIRONMENT_DUNGEON_INTERIOR, LF_MUSIC_PLAYLIST_DUNGEON },
		{ LF_MUSIC_ENVIRONMENT_MAGES_GUILD, LF_MUSIC_PLAYLIST_MAGES_GUILD },
		{ LF_MUSIC_ENVIRONMENT_FIGHTER_TRAINERS, LF_MUSIC_PLAYLIST_KNIGHT },
		{ LF_MUSIC_ENVIRONMENT_INTERIOR, LF_MUSIC_PLAYLIST_INTERIOR },
		{ LF_MUSIC_ENVIRONMENT_PALACE, LF_MUSIC_PLAYLIST_PALACE },
		{ LF_MUSIC_ENVIRONMENT_SHOP, LF_MUSIC_PLAYLIST_SHOP },
		{ LF_MUSIC_ENVIRONMENT_TAVERN, LF_MUSIC_PLAYLIST_TAVERN },
		{ LF_MUSIC_ENVIRONMENT_TEMPLE_GOOD, LF_MUSIC_PLAYLIST_TEMPLE_GOOD },
		{ LF_MUSIC_ENVIRONMENT_TEMPLE_NEUTRAL, LF_MUSIC_PLAYLIST_TEMPLE_NEUTRAL },
		{ LF_MUSIC_ENVIRONMENT_TEMPLE_BAD, LF_MUSIC_PLAYLIST_TEMPLE_BAD },
	};
	static const struct {
		LfMusicWeather  weather;
		LfMusicPlaylist playlist;
	} weathers[] = {
		{ LF_MUSIC_WEATHER_SUNNY, LF_MUSIC_PLAYLIST_SUNNY },
		{ LF_MUSIC_WEATHER_CLOUDY, LF_MUSIC_PLAYLIST_CLOUDY },
		{ LF_MUSIC_WEATHER_OVERCAST, LF_MUSIC_PLAYLIST_OVERCAST },
		{ LF_MUSIC_WEATHER_RAIN, LF_MUSIC_PLAYLIST_RAIN },
		{ LF_MUSIC_WEATHER_SNOW, LF_MUSIC_PLAYLIST_SNOW },
	};
	guint i;
	guint w;

	/* inside, the place decides whatever the weather or time */
	for (i = 0; i < G_N_ELEMENTS(fixed); i++) {
		for (w = 0; w < G_N_ELEMENTS(weathers); w++) {
			g_assert_cmpint(lf_music_select_playlist(fixed[i].environment, weathers[w].weather,
			                                         FALSE, TRUE), ==, fixed[i].playlist);
			g_assert_cmpint(lf_music_select_playlist(fixed[i].environment, weathers[w].weather,
			                                         TRUE, FALSE), ==, fixed[i].playlist);
		}
	}

	/* towns and the wilderness: the weather's list by day, night at night */
	for (w = 0; w < G_N_ELEMENTS(weathers); w++) {
		g_assert_cmpint(lf_music_select_playlist(LF_MUSIC_ENVIRONMENT_CITY, weathers[w].weather,
		                                         FALSE, TRUE), ==, weathers[w].playlist);
		g_assert_cmpint(lf_music_select_playlist(LF_MUSIC_ENVIRONMENT_WILDERNESS,
		                                         weathers[w].weather, FALSE, TRUE),
		                ==, weathers[w].playlist);
		g_assert_cmpint(lf_music_select_playlist(LF_MUSIC_ENVIRONMENT_CITY, weathers[w].weather,
		                                         TRUE, TRUE), ==, LF_MUSIC_PLAYLIST_NIGHT);
	}

	/* dungeon exteriors and graveyards: night by day too (DFU's rule) */
	g_assert_cmpint(lf_music_select_playlist(LF_MUSIC_ENVIRONMENT_DUNGEON_EXTERIOR,
	                                         LF_MUSIC_WEATHER_SUNNY, FALSE, TRUE),
	                ==, LF_MUSIC_PLAYLIST_NIGHT);
	g_assert_cmpint(lf_music_select_playlist(LF_MUSIC_ENVIRONMENT_GRAVEYARD,
	                                         LF_MUSIC_WEATHER_RAIN, FALSE, TRUE),
	                ==, LF_MUSIC_PLAYLIST_NIGHT);
	/* ... unless the rule is off: then they follow the weather by day */
	g_assert_cmpint(lf_music_select_playlist(LF_MUSIC_ENVIRONMENT_GRAVEYARD,
	                                         LF_MUSIC_WEATHER_RAIN, FALSE, FALSE),
	                ==, LF_MUSIC_PLAYLIST_RAIN);
	g_assert_cmpint(lf_music_select_playlist(LF_MUSIC_ENVIRONMENT_DUNGEON_EXTERIOR,
	                                         LF_MUSIC_WEATHER_SUNNY, TRUE, FALSE),
	                ==, LF_MUSIC_PLAYLIST_NIGHT);
}

/* =========================================================================
 * Playlists
 * ========================================================================= */

static void
test_builtin_playlists(void)
{
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(LfHookBus) hooks = NULL;
	g_autoptr(LfMusic) music = NULL;
	g_autoptr(LfMusic) empty = NULL;
	g_autoptr(GError) error = NULL;
	LfTables *tables;
	const gchar * const *songs;
	gint p;

	config = lf_config_new();
	hooks = lf_hook_bus_new();
	tables = lf_tables_get_default();
	g_assert_nonnull(tables);
	g_assert_true(lf_tables_has_table(tables, "music"));
	g_assert_nonnull(lf_tables_get_provenance(tables, "music"));
	music = lf_music_new(config, hooks, tables);

	songs = lf_music_get_playlist_songs(music, LF_MUSIC_PLAYLIST_DUNGEON, FALSE);
	g_assert_nonnull(songs);
	g_assert_cmpuint(g_strv_length((gchar **)songs), ==, 15);
	g_assert_cmpstr(songs[0], ==, "DUNGEON.HMI");
	g_assert_cmpstr(songs[14], ==, "28.HMI");

	songs = lf_music_get_playlist_songs(music, LF_MUSIC_PLAYLIST_DUNGEON, TRUE);
	g_assert_cmpstr(songs[0], ==, "FM_DNGN1.HMI");
	g_assert_cmpstr(songs[1], ==, "FM_DNGN1.HMI");   /* DFU's duplicate */

	songs = lf_music_get_playlist_songs(music, LF_MUSIC_PLAYLIST_TAVERN, FALSE);
	g_assert_true(strv_has(songs, "TAVERN.HMI"));
	g_assert_true(strv_has(songs, "FOLK3.HMI"));

	/* every list but none has songs, in both sets, all "*.HMI" */
	g_assert_null(lf_music_get_playlist_songs(music, LF_MUSIC_PLAYLIST_NONE, FALSE));
	for (p = LF_MUSIC_PLAYLIST_DUNGEON; p <= LF_MUSIC_PLAYLIST_KNIGHT; p++) {
		guint a;

		for (a = 0; a < 2; a++) {
			guint i;

			songs = lf_music_get_playlist_songs(music, (LfMusicPlaylist)p, a == 1);
			g_assert_nonnull(songs);
			for (i = 0; songs[i] != NULL; i++)
				g_assert_true(g_str_has_suffix(songs[i], ".HMI"));
		}
	}

	/* a numeric field the environment rules read */
	{
		gint64 mages;

		g_assert_true(lf_tables_lookup_int(tables, "music", "guilds/mages-guild", &mages));
		g_assert_cmpint(mages, ==, 40);
	}

	/* no tables: no music */
	empty = lf_music_new(config, hooks, NULL);
	g_assert_null(lf_music_get_playlist_songs(empty, LF_MUSIC_PLAYLIST_SUNNY, FALSE));
	(void)error;
}

/* =========================================================================
 * LfMusic in a session
 * ========================================================================= */

/* before a new game nothing plays; outside in the town a sunny/night list */
static void
test_session_exterior(
	Fixture       *f,
	gconstpointer  data
){
	LfMusic *music;
	LfMusicPlaylist expected;
	const gchar * const *songs;
	LfWorld *world;

	(void)data;
	music = lf_session_get_music(f->session);

	/* no space yet */
	step(f->session, 2.0);
	g_assert_cmpint(lf_music_get_playlist(music), ==, LF_MUSIC_PLAYLIST_NONE);
	g_assert_null(lf_music_get_song(music));
	g_assert_cmpuint(f->signals, ==, 0);

	/* the town: inside its location rectangle */
	start_game(f, LF_TS_TOWN_X, LF_TS_TOWN_Y, FALSE);
	world = lf_session_get_world(f->session);
	g_assert_cmpint(lf_world_get_space(world), ==, LF_SPACE_EXTERIOR);
	/*
	 * The start marker lies a tenth of a block south of the town's
	 * blocks (outside its rectangle: the wilderness); half a block north
	 * is inside.
	 */
	g_assert_cmpint(lf_music_get_environment(f->session), ==, LF_MUSIC_ENVIRONMENT_WILDERNESS);
	{
		gfloat feet[3];

		lf_session_get_player_position(f->session, feet);
		feet[2] -= 0.5f * LF_RMB_SIDE;
		lf_session_teleport_player(f->session, feet);
	}
	step(f->session, 1.1);
	g_assert_cmpint(lf_music_get_environment(f->session), ==, LF_MUSIC_ENVIRONMENT_CITY);
	g_assert_cmpint(lf_music_get_current_environment(music), ==, LF_MUSIC_ENVIRONMENT_CITY);
	expected = lf_world_time_is_night(lf_session_get_world_time(f->session)) ?
	           LF_MUSIC_PLAYLIST_NIGHT : LF_MUSIC_PLAYLIST_SUNNY;
	g_assert_cmpint(lf_music_get_playlist(music), ==, expected);
	songs = lf_music_get_playlist_songs(music, expected, FALSE);
	g_assert_true(strv_has(songs, lf_music_get_song(music)));
	g_assert_cmpuint(f->signals, ==, 1);
	g_assert_cmpuint(f->hook_songs->len, ==, 1);
	{
		g_autofree gchar *line = NULL;

		line = g_strdup_printf("%s|%s|city", lf_enum_to_nick(LF_TYPE_MUSIC_PLAYLIST, (gint)expected),
		                       lf_music_get_song(music));
		g_assert_cmpstr(g_ptr_array_index(f->hook_songs, 0), ==, line);
	}

	/* far from the location: the wilderness, the same list, no new song */
	{
		gfloat feet[3];

		lf_session_get_player_position(f->session, feet);
		feet[0] += 2000.0f;
		lf_session_teleport_player(f->session, feet);
	}
	g_assert_cmpint(lf_music_get_environment(f->session), ==, LF_MUSIC_ENVIRONMENT_WILDERNESS);

	/* night falls: the night list */
	lf_world_time_set(lf_session_get_world_time(f->session), 405, 2, 3, 23, 0, 0.0);
	step(f->session, 1.1);
	g_assert_cmpint(lf_music_get_playlist(music), ==, LF_MUSIC_PLAYLIST_NIGHT);
	g_assert_true(strv_has(lf_music_get_playlist_songs(music, LF_MUSIC_PLAYLIST_NIGHT, FALSE),
	                       lf_music_get_song(music)));
}

/* the fixture dungeon and the town's tavern */
static void
test_session_dungeon_and_tavern(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfMusic *music;
	LfWorld *world;
	LfLocation *docks;
	LfMapsFile *maps;
	guint region;
	guint index;

	(void)data;
	use_spaces_world(f);
	music = lf_session_get_music(f->session);

	start_game(f, LF_TS_DUNGEON_X, LF_TS_DUNGEON_Y, TRUE);
	world = lf_session_get_world(f->session);
	g_assert_cmpint(lf_world_get_space(world), ==, LF_SPACE_DUNGEON);
	step(f->session, 1.1);
	g_assert_cmpint(lf_music_get_current_environment(music), ==,
	                LF_MUSIC_ENVIRONMENT_DUNGEON_INTERIOR);
	g_assert_cmpint(lf_music_get_playlist(music), ==, LF_MUSIC_PLAYLIST_DUNGEON);
	g_assert_true(strv_has(lf_music_get_playlist_songs(music, LF_MUSIC_PLAYLIST_DUNGEON, FALSE),
	                       lf_music_get_song(music)));

	/* the tavern of the town (block 0, 0, building 1 is a tavern) */
	maps = lf_world_get_maps(world);
	g_assert_true(lf_maps_file_find_location(maps, NULL, LF_TS_TOWN_NAME, &region, &index, &error));
	docks = lf_maps_file_get_location(maps, region, index, &error);
	g_assert_no_error(error);
	lf_world_enter_building(world, docks, 0, 0, 1, -1, &error);
	g_assert_no_error(error);
	lf_location_unref(docks);
	step(f->session, 1.1);
	g_assert_cmpint(lf_music_get_environment(f->session), ==, LF_MUSIC_ENVIRONMENT_TAVERN);
	g_assert_cmpint(lf_music_get_playlist(music), ==, LF_MUSIC_PLAYLIST_TAVERN);
	g_assert_true(strv_has(lf_music_get_playlist_songs(music, LF_MUSIC_PLAYLIST_TAVERN, FALSE),
	                       lf_music_get_song(music)));
	g_assert_cmpuint(f->signals, ==, 2);
}

/* one check per interval; music-enabled off stops; the last song is not repeated */
static void
test_session_rules(
	Fixture       *f,
	gconstpointer  data
){
	LfMusic *music;
	g_autofree gchar *first = NULL;
	guint i;
	guint signals;

	(void)data;
	music = lf_session_get_music(f->session);
	start_game(f, LF_TS_DUNGEON_X, LF_TS_DUNGEON_Y, TRUE);
	step(f->session, 1.1);
	g_assert_cmpint(lf_music_get_playlist(music), ==, LF_MUSIC_PLAYLIST_DUNGEON);
	first = g_strdup(lf_music_get_song(music));

	/* the next song is never the one that just ended */
	for (i = 0; i < 40; i++) {
		g_autofree gchar *before = NULL;

		before = g_strdup(lf_music_get_song(music));
		lf_music_song_finished(music, f->session);
		g_assert_nonnull(lf_music_get_song(music));
		g_assert_cmpstr(lf_music_get_song(music), !=, before);
	}

	/* music off: within one interval the playlist goes to none */
	signals = f->signals;
	g_object_set(f->world.config, "audio-music-enabled", FALSE, NULL);
	step(f->session, 0.25);
	step(f->session, 1.0);
	g_assert_cmpint(lf_music_get_playlist(music), ==, LF_MUSIC_PLAYLIST_NONE);
	g_assert_null(lf_music_get_song(music));
	g_assert_cmpuint(f->signals, ==, signals + 1);
	g_assert_true(g_str_has_prefix(g_ptr_array_index(f->hook_songs, f->hook_songs->len - 1),
	                               "none|-|"));
	/* song_finished without a playlist does nothing */
	lf_music_song_finished(music, f->session);
	g_assert_null(lf_music_get_song(music));

	/* and back on */
	g_object_set(f->world.config, "audio-music-enabled", TRUE, NULL);
	step(f->session, 1.1);
	g_assert_cmpint(lf_music_get_playlist(music), ==, LF_MUSIC_PLAYLIST_DUNGEON);

	/* the alternate (FM) lists */
	g_object_set(f->world.config, "audio-alternate-music", TRUE, NULL);
	step(f->session, 1.1);
	g_assert_true(strv_has(lf_music_get_playlist_songs(music, LF_MUSIC_PLAYLIST_DUNGEON, TRUE),
	                       lf_music_get_song(music)));
}

/* a seeded session picks the same songs */
static void
test_session_determinism(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(LfSession) other = NULL;
	g_autoptr(LfNewGameOptions) options = NULL;
	g_autoptr(GError) error = NULL;
	guint i;

	(void)data;
	g_object_set(f->world.config, "debug-seed", 1234, NULL);
	g_clear_object(&f->session);
	f->session = lf_ts_world_new_session(&f->world);
	other = lf_ts_world_new_session(&f->world);

	start_game(f, LF_TS_DUNGEON_X, LF_TS_DUNGEON_Y, TRUE);
	options = lf_new_game_options_new_from_config(f->world.config);
	options->cell_x = LF_TS_DUNGEON_X;
	options->cell_y = LF_TS_DUNGEON_Y;
	options->in_dungeon = TRUE;
	g_assert_true(lf_new_game_start(other, options, &error));
	g_assert_no_error(error);

	step(f->session, 1.1);
	step(other, 1.1);
	for (i = 0; i < 10; i++) {
		g_assert_cmpstr(lf_music_get_song(lf_session_get_music(f->session)), ==,
		                lf_music_get_song(lf_session_get_music(other)));
		lf_music_song_finished(lf_session_get_music(f->session), f->session);
		lf_music_song_finished(lf_session_get_music(other), other);
	}
}

/* a song manager with custom lists, updated by hand */
static void
test_custom_table(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(LfTables) tables = NULL;
	g_autoptr(LfMusic) music = NULL;
	guint i;
	gboolean seen[4] = { FALSE, FALSE, FALSE, FALSE };

	(void)data;
	tables = fixture_tables();
	music = lf_music_new(f->world.config, f->world.hooks, tables);
	start_game(f, LF_TS_DUNGEON_X, LF_TS_DUNGEON_Y, TRUE);

	lf_music_update(music, f->session, 1.0 / 60.0);
	g_assert_cmpint(lf_music_get_playlist(music), ==, LF_MUSIC_PLAYLIST_DUNGEON);
	g_assert_true(g_strcmp0(lf_music_get_song(music), "00.HMI") == 0 ||
	              g_strcmp0(lf_music_get_song(music), "01.HMI") == 0);
	/* a list of two alternates strictly */
	for (i = 0; i < 6; i++) {
		g_autofree gchar *before = g_strdup(lf_music_get_song(music));

		lf_music_song_finished(music, f->session);
		g_assert_cmpstr(lf_music_get_song(music), !=, before);
		seen[lf_music_get_song(music)[1] - '0'] = TRUE;
	}
	g_assert_true(seen[0] && seen[1]);

	/* a playlist without songs (palace is not in the table) plays nothing */
	g_assert_null(lf_music_get_playlist_songs(music, LF_MUSIC_PLAYLIST_PALACE, FALSE));
	g_assert_cmpstr(lf_music_get_playlist_songs(music, LF_MUSIC_PLAYLIST_SUNNY, TRUE)[0], ==,
	                "03.HMI");
}

/* =========================================================================
 * LfAmbience
 * ========================================================================= */

static void
test_ambience_presets(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfAmbience *ambience;
	LfWorldTime *clock;

	(void)data;
	ambience = lf_session_get_ambience(f->session);
	g_assert_cmpint(lf_ambience_select_preset(f->session), ==, LF_AMBIENT_PRESET_NONE);
	step(f->session, 1.0);
	g_assert_cmpint(lf_ambience_get_preset(ambience), ==, LF_AMBIENT_PRESET_NONE);
	g_assert_cmpuint(lf_ambience_get_played_count(ambience), ==, 0);

	/* outside: day birds, night crickets */
	start_game(f, LF_TS_TOWN_X, LF_TS_TOWN_Y, FALSE);
	clock = lf_session_get_world_time(f->session);
	lf_world_time_set(clock, 405, 2, 3, 12, 0, 0.0);
	g_assert_cmpint(lf_ambience_select_preset(f->session), ==, LF_AMBIENT_PRESET_SUNNY_DAY);
	lf_world_time_set(clock, 405, 2, 3, 23, 0, 0.0);
	g_assert_cmpint(lf_ambience_select_preset(f->session), ==, LF_AMBIENT_PRESET_CLEAR_NIGHT);
	step(f->session, 0.1);
	g_assert_cmpint(lf_ambience_get_preset(ambience), ==, LF_AMBIENT_PRESET_CLEAR_NIGHT);
	(void)error;
}

/* in the dungeon the drips and groans come every 4 .. 35 s, a few metres away */
static void
test_ambience_dungeon(
	Fixture       *f,
	gconstpointer  data
){
	static const gint dungeon_clips[] = { 63, 64, 65, 66, 67, 68, 69, 70, 71, 72, 73, 74, 75, 76 };
	LfAmbience *ambience;
	guint played;
	guint i;
	guint ambient;

	(void)data;
	ambience = lf_session_get_ambience(f->session);
	start_game(f, LF_TS_DUNGEON_X, LF_TS_DUNGEON_Y, TRUE);
	g_array_set_size(f->sounds, 0);

	step(f->session, 0.1);
	g_assert_cmpint(lf_ambience_get_preset(ambience), ==, LF_AMBIENT_PRESET_DUNGEON);
	played = lf_ambience_get_played_count(ambience);

	/* 120 s: at least 120 / 35 clips, at most 120 / 4 + 1 */
	step(f->session, 120.0);
	g_assert_cmpuint(lf_ambience_get_played_count(ambience) - played, >=, 3);
	g_assert_cmpuint(lf_ambience_get_played_count(ambience) - played, <=, 31);

	ambient = 0;
	for (i = 0; i < f->sounds->len; i++) {
		const Sound *sound = &g_array_index(f->sounds, Sound, i);
		gboolean listed;
		guint c;

		listed = FALSE;
		for (c = 0; c < G_N_ELEMENTS(dungeon_clips); c++)
			listed = listed || sound->clip == dungeon_clips[c];
		if (!listed)
			continue;   /* footsteps and the like */
		ambient++;
		g_assert_true(sound->positional);
	}
	g_assert_cmpuint(ambient, >=, lf_ambience_get_played_count(ambience) - played);

	/* the last ambient clip was 4 .. 8 m from the player's eyes */
	{
		gdouble dx;
		gdouble dy;
		gdouble dz;
		gdouble distance;
		const Sound *last = NULL;

		for (i = 0; i < f->sounds->len; i++) {
			const Sound *sound = &g_array_index(f->sounds, Sound, i);
			guint c;

			for (c = 0; c < G_N_ELEMENTS(dungeon_clips); c++) {
				if (sound->clip == dungeon_clips[c])
					last = sound;
			}
		}
		g_assert_nonnull(last);
		dx = (gdouble)last->position[0] - (gdouble)last->player[0];
		dy = (gdouble)last->position[1] - ((gdouble)last->player[1] + (gdouble)LF_CAMERA_RIG_EYE_HEIGHT);
		dz = (gdouble)last->position[2] - (gdouble)last->player[2];
		distance = sqrt(dx * dx + dy * dy + dz * dz);
		g_assert_cmpfloat(distance, >=, 4.0 - 1e-3);
		g_assert_cmpfloat(distance, <=, 8.0 + 1e-3);
	}
}

/* building interiors are quiet */
static void
test_ambience_interior(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfAmbience *ambience;
	LfWorld *world;
	LfLocation *docks;
	guint region;
	guint index;
	guint played;

	(void)data;
	use_spaces_world(f);
	ambience = lf_session_get_ambience(f->session);
	start_game(f, LF_TS_TOWN_X, LF_TS_TOWN_Y, FALSE);
	world = lf_session_get_world(f->session);
	g_assert_true(lf_maps_file_find_location(lf_world_get_maps(world), NULL, LF_TS_TOWN_NAME,
	                                         &region, &index, &error));
	docks = lf_maps_file_get_location(lf_world_get_maps(world), region, index, &error);
	g_assert_true(lf_world_enter_building(world, docks, 0, 0, 1, -1, &error));
	lf_location_unref(docks);
	step(f->session, 0.1);
	g_assert_cmpint(lf_ambience_get_preset(ambience), ==, LF_AMBIENT_PRESET_NONE);
	played = lf_ambience_get_played_count(ambience);
	step(f->session, 60.0);
	g_assert_cmpuint(lf_ambience_get_played_count(ambience), ==, played);
}

/* =========================================================================
 * LfMusicPlayer
 * ========================================================================= */

#ifdef LRG_AUDIO_HAS_MIDI_SYNTH

/* writes @bytes as @name into @dir */
static gchar *
write_file(
	const gchar *dir,
	const gchar *name,
	GBytes      *bytes
){
	g_autoptr(GError) error = NULL;
	gchar *path;

	path = g_build_filename(dir, name, NULL);
	g_assert_true(g_file_set_contents(path, g_bytes_get_data(bytes, NULL),
	                                  (gssize)g_bytes_get_size(bytes), &error));
	g_assert_no_error(error);
	return path;
}

/* a configuration whose audio.soundfont is the synthetic bank */
static void
use_fixture_soundfont(Fixture *f)
{
	g_autoptr(GBytes) sf2 = NULL;
	g_autofree gchar *path = NULL;

	sf2 = lf_tm4_sf2();
	path = write_file(f->world.root, "test.sf2", sf2);
	g_object_set(f->world.config, "audio-soundfont", path, NULL);
}

/* replaces the fixture's MIDI.BSA */
static void
use_midi_bsa(
	Fixture  *f,
	gboolean  looped
){
	static const gchar * const names[] = { "00.HMI", "01.HMI", "02.HMI", "03.HMI" };
	g_autoptr(GBytes) bsa = NULL;
	g_autofree gchar *path = NULL;

	bsa = lf_tm4_midi_bsa_named(G_N_ELEMENTS(names), names, looped);
	path = write_file(f->world.arena2, "MIDI.BSA", bsa);
}

static void
test_player_errors(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfMusicPlayer) player = NULL;
	g_autofree gchar *bad = NULL;
	g_autoptr(GBytes) junk = NULL;

	(void)data;

	/* audio.soundfont set but missing */
	g_object_set(f->world.config, "audio-soundfont", "/nonexistent/x.sf2", NULL);
	player = lf_music_player_new_full(f->world.config, f->world.vfs, FALSE, &error);
	g_assert_null(player);
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);

	/* a file that is no SoundFont */
	junk = g_bytes_new_static("not a soundfont", 15);
	bad = write_file(f->world.root, "bad.sf2", junk);
	g_object_set(f->world.config, "audio-soundfont", bad, NULL);
	use_midi_bsa(f, TRUE);
	player = lf_music_player_new_full(f->world.config, f->world.vfs, FALSE, &error);
	g_assert_null(player);
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);

	/* no MIDI.BSA */
	use_fixture_soundfont(f);
	{
		g_autofree gchar *path = g_build_filename(f->world.arena2, "MIDI.BSA", NULL);

		g_remove(path);
	}
	player = lf_music_player_new_full(f->world.config, f->world.vfs, FALSE, &error);
	g_assert_null(player);
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
}

static void
test_player_play(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfMusicPlayer) player = NULL;
	guint i;

	(void)data;
	use_fixture_soundfont(f);
	use_midi_bsa(f, TRUE);
	g_object_set(f->world.config, "audio-music-volume", 0.5, "audio-master-volume", 0.5, NULL);

	player = lf_music_player_new_full(f->world.config, f->world.vfs, FALSE, &error);
	g_assert_no_error(error);
	g_assert_nonnull(player);
	g_assert_false(lf_music_player_has_stream(player));
	g_assert_false(lf_music_player_is_playing(player));
	g_assert_null(lf_music_player_get_song(player));

	/* a looped song plays on and on */
	g_assert_true(lf_music_player_play(player, "01.HMI", &error));
	g_assert_no_error(error);
	g_assert_true(lf_music_player_is_playing(player));
	g_assert_cmpstr(lf_music_player_get_song(player), ==, "01.HMI");
	for (i = 0; i < 600; i++)
		lf_music_player_update(player, 1.0 / 60.0);
	g_assert_true(lf_music_player_is_playing(player));
	g_assert_cmpfloat_with_epsilon(lf_music_player_get_volume(player), 0.25, 1e-9);
	g_assert_cmpfloat(lf_music_player_get_position(player), >, 0.0);

	/* the same song again changes nothing; a missing one is an error */
	g_assert_true(lf_music_player_play(player, "01.hmi", &error) ||
	              g_error_matches(error, LF_ERROR, LF_ERROR_NOT_FOUND));
	g_clear_error(&error);
	g_assert_false(lf_music_player_play(player, "NOSUCH.HMI", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	g_assert_cmpstr(lf_music_player_get_song(player), !=, "NOSUCH.HMI");

	/* a crossfade to another song, then stop */
	g_assert_true(lf_music_player_play(player, "02.HMI", &error));
	g_assert_cmpstr(lf_music_player_get_song(player), ==, "02.HMI");
	lf_music_player_stop(player);
	g_assert_false(lf_music_player_is_playing(player));
	g_assert_null(lf_music_player_get_song(player));
	lf_music_player_update(player, 2.0);
}

/* the player follows a song manager and reports songs that end */
static void
test_player_follows_music(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfMusicPlayer) player = NULL;
	g_autoptr(LfTables) tables = NULL;
	g_autoptr(LfMusic) music = NULL;
	g_autofree gchar *first = NULL;
	guint i;

	(void)data;
	use_fixture_soundfont(f);
	use_midi_bsa(f, FALSE);      /* songs that play once */
	tables = fixture_tables();
	music = lf_music_new(f->world.config, f->world.hooks, tables);
	start_game(f, LF_TS_DUNGEON_X, LF_TS_DUNGEON_Y, TRUE);
	lf_music_update(music, f->session, 1.0 / 60.0);
	g_assert_nonnull(lf_music_get_song(music));

	player = lf_music_player_new_full(f->world.config, f->world.vfs, FALSE, &error);
	g_assert_no_error(error);
	lf_music_player_attach(player, music, f->session);
	/* the song playing already is picked up */
	g_assert_cmpstr(lf_music_player_get_song(player), ==, lf_music_get_song(music));
	g_assert_true(lf_music_player_is_playing(player));
	first = g_strdup(lf_music_get_song(music));

	/* the song (a few notes at 120 bpm) ends; the manager picks the other one */
	for (i = 0; i < 60 * 30 && g_strcmp0(lf_music_get_song(music), first) == 0; i++)
		lf_music_player_update(player, 1.0 / 60.0);
	g_assert_cmpstr(lf_music_get_song(music), !=, first);
	g_assert_cmpstr(lf_music_player_get_song(player), ==, lf_music_get_song(music));
	g_assert_true(lf_music_player_is_playing(player));

	/* the manager stopping the music stops the player */
	g_object_set(f->world.config, "audio-music-enabled", FALSE, NULL);
	lf_music_update(music, f->session, 2.0);
	g_assert_null(lf_music_get_song(music));
	g_assert_null(lf_music_player_get_song(player));
	g_assert_false(lf_music_player_is_playing(player));

	/* detached: the manager's songs no longer reach it */
	lf_music_player_attach(player, NULL, NULL);
	g_object_set(f->world.config, "audio-music-enabled", TRUE, NULL);
	lf_music_update(music, f->session, 2.0);
	g_assert_nonnull(lf_music_get_song(music));
	g_assert_null(lf_music_player_get_song(player));
}

#endif /* LRG_AUDIO_HAS_MIDI_SYNTH */

/* =========================================================================
 * lf.music from a script
 * ========================================================================= */

static void
test_script_api(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(LfModHost) host = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *dir = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *owner = NULL;
	LrgScripting *scripting;
	GValue value = G_VALUE_INIT;

	(void)data;
	if (!lrg_scripting_manager_is_available(lrg_scripting_manager_get_default(),
	                                        LRG_SCRIPT_LANGUAGE_LUA)) {
		g_test_skip("the lua scripting backend is not built into libregnum");
		return;
	}
	start_game(f, LF_TS_DUNGEON_X, LF_TS_DUNGEON_Y, TRUE);
	step(f->session, 1.1);

	host = lf_mod_host_new(f->world.config, f->world.hooks, NULL);
	lf_mod_host_set_session(host, f->session);
	dir = g_build_filename(g_get_user_data_dir(), "scripts", NULL);
	g_assert_cmpint(g_mkdir_with_parents(dir, 0700), ==, 0);
	path = g_build_filename(dir, "music.lua", NULL);
	g_assert_true(g_file_set_contents(path,
		"result = lf.music.environment() .. '|' .. lf.music.playlist() .. '|' ..\n"
		"         tostring(lf.music.song() ~= nil) .. '|' .. lf.music.ambient_preset() .. '|' ..\n"
		"         tostring(lf.music.ambient_played() >= 0) .. '|' ..\n"
		"         tostring(lf.music.song == lf_music_song) .. '|' ..\n"
		"         tostring(not pcall(lf.music.song, 1))\n", -1, &error));
	owner = lf_mod_host_load_script_file(host, path, &error);
	g_assert_no_error(error);
	scripting = LRG_SCRIPTING(lf_mod_host_get_scripting(host, owner));
	g_assert_true(lrg_scripting_get_global(scripting, "result", &value, &error));
	g_assert_no_error(error);
	g_assert_cmpstr(g_value_get_string(&value), ==,
	                "dungeon-interior|dungeon|true|dungeon|true|true|true");
	g_value_unset(&value);
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/music/select-playlist", test_select_playlist);
	g_test_add_func("/music/builtin-playlists", test_builtin_playlists);
	g_test_add("/music/session/exterior", Fixture, NULL,
	           fixture_setup, test_session_exterior, fixture_teardown);
	g_test_add("/music/session/dungeon-and-tavern", Fixture, NULL,
	           fixture_setup, test_session_dungeon_and_tavern, fixture_teardown);
	g_test_add("/music/session/rules", Fixture, NULL,
	           fixture_setup, test_session_rules, fixture_teardown);
	g_test_add("/music/session/determinism", Fixture, NULL,
	           fixture_setup, test_session_determinism, fixture_teardown);
	g_test_add("/music/custom-table", Fixture, NULL,
	           fixture_setup, test_custom_table, fixture_teardown);
	g_test_add("/music/ambience/presets", Fixture, NULL,
	           fixture_setup, test_ambience_presets, fixture_teardown);
	g_test_add("/music/ambience/dungeon", Fixture, NULL,
	           fixture_setup, test_ambience_dungeon, fixture_teardown);
	g_test_add("/music/ambience/interior", Fixture, NULL,
	           fixture_setup, test_ambience_interior, fixture_teardown);
#ifdef LRG_AUDIO_HAS_MIDI_SYNTH
	g_test_add("/music/player/errors", Fixture, NULL,
	           fixture_setup, test_player_errors, fixture_teardown);
	g_test_add("/music/player/play", Fixture, NULL,
	           fixture_setup, test_player_play, fixture_teardown);
	g_test_add("/music/player/follows-music", Fixture, NULL,
	           fixture_setup, test_player_follows_music, fixture_teardown);
#endif
	g_test_add("/music/script-api", Fixture, NULL,
	           fixture_setup, test_script_api, fixture_teardown);

	return g_test_run();
}
