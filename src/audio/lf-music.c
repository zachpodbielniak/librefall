/*
 * lf-music.c - the song manager: which MIDI.BSA song plays where
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Ported from Daggerfall Unity's SongManager (Assets/Scripts/Game/
 * SongManager.cs, Copyright (C) 2009-2023 Daggerfall Workshop, MIT
 * License, original author Gavin Clayton, contributor Numidium) and the
 * location rectangle of its PlayerGPS (Assets/Scripts/Internal/
 * PlayerGPS.cs, same copyright and license).  See docs/licenses.org.
 *
 * The flow, once per LF_MUSIC_CHECK_INTERVAL of simulated time:
 *
 *   1. the context: where the player is (lf_music_get_environment(),
 *      SongManager.UpdatePlayerMusicEnvironment), the weather (the
 *      session's #LfWeather, M8 travel lane), day or night, the game
 *      day and the location;
 *   2. the playlist for it (lf_music_select_playlist(),
 *      SongManager.AssignPlaylist), or none while audio.music-enabled is
 *      off or before the first space;
 *   3. a song: when the playlist changed, the game day changed (a new
 *      song every day) or the location changed, a song is drawn from the
 *      session's LfRandom, never the one playing when the list has
 *      another; then the music-changed hook and the song-changed signal.
 *
 * Deviation from DFU, by the contract: DFU picks a song from the game
 * day (DFRandom seeded with it, a dungeon's header field for dungeons,
 * the day in sequence for taverns); librefall draws every pick from the
 * session's LfRandom so a seeded session plays the same songs.  A temple
 * whose faction is no known temple plays the interior list (DFU kept the
 * previous environment).
 *
 * The playlists and the guild / temple faction ids are data
 * (data/tables/music.yaml).  Nothing here touches audio: LfMusicPlayer
 * follows song-changed.
 */

#include "librefall.h"

#include <math.h>
#include <string.h>

/* SongManager.GetTempleIndex: a temple's alignment */
typedef enum {
	TEMPLE_NONE,
	TEMPLE_GOOD,
	TEMPLE_NEUTRAL,
	TEMPLE_BAD
} TempleAlignment;

/* the 199/10 editor flat (dungeon start marker) carries the castle flag */
#define EDITOR_FLAT_ARCHIVE   (199)
#define START_MARKER_RECORD   (10)

#define N_PLAYLISTS (LF_MUSIC_PLAYLIST_KNIGHT + 1)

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

	/* the last check */
	gdouble             check_timer;  /* simulated seconds until the next check */
	gboolean            checked;      /* a check happened since creation */
	gboolean            alternate;    /* audio.alternate-music of the last check */
	gint64              game_day;     /* classic minutes / 1440 */
	gchar              *location_key; /* "region:location", "" without a location */

	/* the playlists, read once from the tables: [alternate][playlist] */
	gchar             **lists[2][N_PLAYLISTS];
	gboolean            lists_loaded[2][N_PLAYLISTS];

	/* caches of lf_music_get_environment() */
	gchar              *faction_key;  /* space key whose faction is cached */
	gint                faction_id;
	GHashTable         *castle_blocks; /* RDB block name -> GINT_TO_POINTER (1 + castle) */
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
	guint a;
	guint p;

	self = LF_MUSIC(object);
	g_free(self->song);
	g_free(self->location_key);
	g_free(self->faction_key);
	g_hash_table_unref(self->castle_blocks);
	for (a = 0; a < 2; a++) {
		for (p = 0; p < N_PLAYLISTS; p++)
			g_strfreev(self->lists[a][p]);
	}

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
	self->check_timer = 0.0;
	self->checked = FALSE;
	self->game_day = -1;
	self->location_key = g_strdup("");
	self->faction_key = NULL;
	self->faction_id = -1;
	self->castle_blocks = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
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

/* =========================================================================
 * Environment (SongManager.UpdatePlayerMusicEnvironment)
 * ========================================================================= */

/*
 * environment_for_location_type:
 * Outside, inside a location's rectangle: dungeons, covens and poor
 * homes play the dungeon exterior list, graveyards their own, towns,
 * farms, wealthy homes, taverns and temples the city lists.
 */
static LfMusicEnvironment
environment_for_location_type(LfLocationType type)
{
	switch (type) {
	case LF_LOCATION_TYPE_DUNGEON_KEEP:
	case LF_LOCATION_TYPE_DUNGEON_LABYRINTH:
	case LF_LOCATION_TYPE_DUNGEON_RUIN:
	case LF_LOCATION_TYPE_COVEN:
	case LF_LOCATION_TYPE_HOME_POOR:
		return LF_MUSIC_ENVIRONMENT_DUNGEON_EXTERIOR;
	case LF_LOCATION_TYPE_GRAVEYARD:
		return LF_MUSIC_ENVIRONMENT_GRAVEYARD;
	case LF_LOCATION_TYPE_HOME_FARMS:
	case LF_LOCATION_TYPE_HOME_WEALTHY:
	case LF_LOCATION_TYPE_TAVERN:
	case LF_LOCATION_TYPE_TOWN_CITY:
	case LF_LOCATION_TYPE_TOWN_HAMLET:
	case LF_LOCATION_TYPE_TOWN_VILLAGE:
	case LF_LOCATION_TYPE_RELIGION_TEMPLE:
		return LF_MUSIC_ENVIRONMENT_CITY;
	default:
		return LF_MUSIC_ENVIRONMENT_WILDERNESS;
	}
}

/*
 * player_in_location_rect:
 * PlayerGPS.CalculateWorldLocationRect: the location's block grid (width
 * x height RMB blocks) from its block (0, 0) origin, which is where the
 * overworld placed the pixel's scene; blocks extend east (+X) and north
 * (-Z).  FALSE when the pixel is not loaded.
 */
static gboolean
player_in_location_rect(
	LfSession   *session,
	LfOverworld *overworld,
	LfLocation  *location
){
	gfloat origin[3];
	gfloat feet[3];
	gint map_x;
	gint map_y;
	gfloat width;
	gfloat height;

	lf_overworld_get_current_map_pixel(overworld, &map_x, &map_y);
	if (!lf_overworld_get_pixel_scene_origin(overworld, map_x, map_y, origin))
		return FALSE;
	lf_session_get_player_position(session, feet);
	width = (gfloat)lf_location_get_width(location) * LF_RMB_SIDE;
	height = (gfloat)lf_location_get_height(location) * LF_RMB_SIDE;
	return feet[0] >= origin[0] && feet[0] <= origin[0] + width &&
	       feet[2] <= origin[2] && feet[2] >= origin[2] - height;
}

/* the guild faction id named @key in music.yaml, -1 without */
static gint
guild_faction(
	LfTables    *tables,
	const gchar *key
){
	g_autofree gchar *path = NULL;
	gint64 value;

	if (tables == NULL)
		return -1;
	path = g_strdup_printf("guilds/%s", key);
	if (!lf_tables_lookup_int(tables, "music", path, &value))
		return -1;
	return (gint)value;
}

/*
 * temple_alignment:
 * SongManager.GetTempleIndex + templeAlignments: the faction may be the
 * temple's own or its god's.
 */
static TempleAlignment
temple_alignment(
	LfTables *tables,
	gint      faction
){
	guint i;

	if (tables == NULL || faction < 0)
		return TEMPLE_NONE;
	for (i = 0; ; i++) {
		g_autofree gchar *temple_path = NULL;
		g_autofree gchar *god_path = NULL;
		g_autofree gchar *alignment_path = NULL;
		g_autofree gchar *alignment = NULL;
		gint64 temple;
		gint64 god;

		temple_path = g_strdup_printf("temples/%u/temple", i);
		god_path = g_strdup_printf("temples/%u/god", i);
		alignment_path = g_strdup_printf("temples/%u/alignment", i);
		if (!lf_tables_lookup_int(tables, "music", temple_path, &temple))
			return TEMPLE_NONE;
		if (!lf_tables_lookup_int(tables, "music", god_path, &god))
			god = -1;
		if ((gint64)faction != temple && (gint64)faction != god)
			continue;
		alignment = lf_tables_lookup_string(tables, "music", alignment_path);
		if (g_strcmp0(alignment, "good") == 0)
			return TEMPLE_GOOD;
		if (g_strcmp0(alignment, "bad") == 0)
			return TEMPLE_BAD;
		return TEMPLE_NEUTRAL;
	}
}

/*
 * interior_faction:
 * The owning faction of the building the player is in: the RMB block
 * header's building data (DFU BuildingDirectory -> PlayerEnterExit
 * .FactionID).  Cached per space key, since decoding the block is not
 * free; -1 when the block cannot be read.
 */
static gint
interior_faction(
	LfMusic       *music,
	LfWorld       *world,
	LfBuildingKey *key
){
	g_autofree gchar *space_key = NULL;
	g_autoptr(LfRmbBlock) block = NULL;
	LfLocation *location;
	LfBlocksFile *blocks;
	const LfRmbBuildingData *data;
	const gchar *raw;
	const gchar *name;
	guint index;
	guint count;

	space_key = lf_world_get_space_key(world);
	if (music != NULL && g_strcmp0(music->faction_key, space_key) == 0)
		return music->faction_id;

	location = lf_world_get_location(world);
	blocks = lf_world_get_blocks(world);
	if (location == NULL || blocks == NULL)
		return -1;
	raw = lf_location_get_block_name(location, key->block_x, key->block_y);
	name = raw != NULL ? lf_blocks_file_check_name(blocks, raw) : NULL;
	if (name == NULL || !lf_blocks_file_find_block(blocks, name, &index))
		return -1;
	block = lf_blocks_file_get_rmb(blocks, index, NULL);
	if (block == NULL)
		return -1;
	data = lf_rmb_block_get_building_data(block, &count);
	if (data == NULL || key->record >= count)
		return -1;

	if (music != NULL) {
		g_free(music->faction_key);
		music->faction_key = g_steal_pointer(&space_key);
		music->faction_id = (gint)data[key->record].faction_id;
	}
	return (gint)data[key->record].faction_id;
}

/*
 * rdb_is_castle:
 * DaggerfallBillboard: a block's start marker (editor flat 199/10) with a
 * non-zero magnitude flags a castle block (the non-hostile halls of the
 * main story castles).
 */
static gboolean
rdb_is_castle(LfRdbBlock *block)
{
	guint root;

	for (root = 0; root < lf_rdb_block_get_root_count(block); root++) {
		const LfRdbObject *objects;
		guint n;
		guint i;

		objects = lf_rdb_block_get_objects(block, root, &n);
		for (i = 0; i < n; i++) {
			const LfRdbFlatResource *flat;

			if (objects[i].type != LF_RDB_RESOURCE_TYPE_FLAT)
				continue;
			flat = &objects[i].resources.flat_resource;
			if (flat->texture_archive == EDITOR_FLAT_ARCHIVE &&
			    flat->texture_record == START_MARKER_RECORD &&
			    flat->magnitude != 0)
				return TRUE;
		}
	}
	return FALSE;
}

/*
 * player_in_castle_block:
 * PlayerEnterExit.IsPlayerInsideDungeonCastle: the dungeon block under
 * the player (DaggerfallDungeon lays block (X, Z) at (X, 0, Z) x RDBSide
 * in Unity space; engine Z is Unity's mirrored) is a castle block.  Each
 * block's flag is decoded once and cached on @music.
 */
static gboolean
player_in_castle_block(
	LfMusic   *music,
	LfSession *session,
	LfWorld   *world
){
	const LfDungeonBlock *dungeon;
	LfLocation *location;
	LfBlocksFile *blocks;
	gfloat feet[3];
	gint block_x;
	gint block_z;
	guint n;
	guint i;

	location = lf_world_get_location(world);
	blocks = lf_world_get_blocks(world);
	if (location == NULL || blocks == NULL)
		return FALSE;
	lf_session_get_player_position(session, feet);
	block_x = (gint)floorf(feet[0] / LF_RDB_SIDE);
	block_z = (gint)floorf(-feet[2] / LF_RDB_SIDE);

	dungeon = lf_location_get_dungeon_blocks(location, &n);
	for (i = 0; dungeon != NULL && i < n; i++) {
		gpointer cached;
		gboolean castle;

		if ((gint)dungeon[i].x != block_x || (gint)dungeon[i].z != block_z)
			continue;

		cached = music != NULL ? g_hash_table_lookup(music->castle_blocks, dungeon[i].block_name) : NULL;
		if (cached != NULL)
			return GPOINTER_TO_INT(cached) == 2;

		castle = FALSE;
		{
			g_autoptr(LfRdbBlock) rdb = NULL;
			guint index;

			if (lf_blocks_file_find_block(blocks, dungeon[i].block_name, &index))
				rdb = lf_blocks_file_get_rdb(blocks, index, NULL);
			if (rdb != NULL)
				castle = rdb_is_castle(rdb);
		}
		if (music != NULL)
			g_hash_table_insert(music->castle_blocks, g_strdup(dungeon[i].block_name),
			                    GINT_TO_POINTER(castle ? 2 : 1));
		return castle;
	}
	return FALSE;
}

/* inside a building: SongManager's building type switch */
static LfMusicEnvironment
interior_environment(
	LfMusic   *music,
	LfSession *session,
	LfWorld   *world
){
	LfBuildingKey key;
	LfTables *tables;
	gint building_type;
	gint faction;

	if (!lf_world_get_interior(world, &key, &building_type))
		return LF_MUSIC_ENVIRONMENT_INTERIOR;
	tables = music != NULL && music->tables != NULL ? music->tables : lf_session_get_tables(session);

	switch (building_type) {
	case LF_BUILDING_TYPE_ALCHEMIST:
	case LF_BUILDING_TYPE_ARMORER:
	case LF_BUILDING_TYPE_BANK:
	case LF_BUILDING_TYPE_BOOKSELLER:
	case LF_BUILDING_TYPE_CLOTHING_STORE:
	case LF_BUILDING_TYPE_FURNITURE_STORE:
	case LF_BUILDING_TYPE_GEM_STORE:
	case LF_BUILDING_TYPE_GENERAL_STORE:
	case LF_BUILDING_TYPE_LIBRARY:
	case LF_BUILDING_TYPE_PAWN_SHOP:
	case LF_BUILDING_TYPE_WEAPON_SMITH:
		return LF_MUSIC_ENVIRONMENT_SHOP;
	case LF_BUILDING_TYPE_TAVERN:
		return LF_MUSIC_ENVIRONMENT_TAVERN;
	case LF_BUILDING_TYPE_PALACE:
		return LF_MUSIC_ENVIRONMENT_PALACE;
	case LF_BUILDING_TYPE_GUILD_HALL:
		faction = interior_faction(music, world, &key);
		if (faction >= 0 && faction == guild_faction(tables, "mages-guild"))
			return LF_MUSIC_ENVIRONMENT_MAGES_GUILD;
		return LF_MUSIC_ENVIRONMENT_INTERIOR;
	case LF_BUILDING_TYPE_TEMPLE:
		faction = interior_faction(music, world, &key);
		if (faction >= 0 && faction == guild_faction(tables, "fighters-guild"))
			return LF_MUSIC_ENVIRONMENT_FIGHTER_TRAINERS;
		switch (temple_alignment(tables, faction)) {
		case TEMPLE_GOOD:
			return LF_MUSIC_ENVIRONMENT_TEMPLE_GOOD;
		case TEMPLE_NEUTRAL:
			return LF_MUSIC_ENVIRONMENT_TEMPLE_NEUTRAL;
		case TEMPLE_BAD:
			return LF_MUSIC_ENVIRONMENT_TEMPLE_BAD;
		case TEMPLE_NONE:
		default:
			return LF_MUSIC_ENVIRONMENT_INTERIOR;
		}
	default:
		return LF_MUSIC_ENVIRONMENT_INTERIOR;
	}
}

LfMusicEnvironment
lf_music_get_environment(LfSession *session)
{
	LfWorld *world;
	LfMusic *music;

	g_return_val_if_fail(LF_IS_SESSION(session), LF_MUSIC_ENVIRONMENT_WILDERNESS);

	world = lf_session_get_world(session);
	if (world == NULL)
		return LF_MUSIC_ENVIRONMENT_WILDERNESS;
	/* the session's song manager holds the caches (absent while it is built) */
	music = lf_session_get_music(session);

	switch (lf_world_get_space(world)) {
	case LF_SPACE_EXTERIOR: {
		LfOverworld *overworld;
		LfLocation *location;

		overworld = lf_world_get_overworld(world);
		location = overworld != NULL ? lf_overworld_get_current_location(overworld) : NULL;
		if (location == NULL || !player_in_location_rect(session, overworld, location))
			return LF_MUSIC_ENVIRONMENT_WILDERNESS;
		return environment_for_location_type(lf_location_get_summary(location)->location_type);
	}
	case LF_SPACE_DUNGEON:
		if (player_in_castle_block(music, session, world))
			return LF_MUSIC_ENVIRONMENT_CASTLE;
		return LF_MUSIC_ENVIRONMENT_DUNGEON_INTERIOR;
	case LF_SPACE_INTERIOR:
		return interior_environment(music, session, world);
	case LF_SPACE_NONE:
	default:
		return LF_MUSIC_ENVIRONMENT_WILDERNESS;
	}
}

/* =========================================================================
 * Playlist (SongManager.AssignPlaylist)
 * ========================================================================= */

LfMusicPlaylist
lf_music_select_playlist(
	LfMusicEnvironment environment,
	LfMusicWeather     weather,
	gboolean           night,
	gboolean           dungeon_exterior_is_night
){
	switch (environment) {
	case LF_MUSIC_ENVIRONMENT_DUNGEON_EXTERIOR:
	case LF_MUSIC_ENVIRONMENT_GRAVEYARD:
		/* DFU plays the night list there by day too */
		if (dungeon_exterior_is_night || night)
			return LF_MUSIC_PLAYLIST_NIGHT;
		break;
	case LF_MUSIC_ENVIRONMENT_CITY:
	case LF_MUSIC_ENVIRONMENT_WILDERNESS:
		if (night)
			return LF_MUSIC_PLAYLIST_NIGHT;
		break;
	case LF_MUSIC_ENVIRONMENT_CASTLE:
		return LF_MUSIC_PLAYLIST_CASTLE;
	case LF_MUSIC_ENVIRONMENT_DUNGEON_INTERIOR:
		return LF_MUSIC_PLAYLIST_DUNGEON;
	case LF_MUSIC_ENVIRONMENT_MAGES_GUILD:
		return LF_MUSIC_PLAYLIST_MAGES_GUILD;
	case LF_MUSIC_ENVIRONMENT_FIGHTER_TRAINERS:
		return LF_MUSIC_PLAYLIST_KNIGHT;
	case LF_MUSIC_ENVIRONMENT_INTERIOR:
		return LF_MUSIC_PLAYLIST_INTERIOR;
	case LF_MUSIC_ENVIRONMENT_PALACE:
		return LF_MUSIC_PLAYLIST_PALACE;
	case LF_MUSIC_ENVIRONMENT_SHOP:
		return LF_MUSIC_PLAYLIST_SHOP;
	case LF_MUSIC_ENVIRONMENT_TAVERN:
		return LF_MUSIC_PLAYLIST_TAVERN;
	case LF_MUSIC_ENVIRONMENT_TEMPLE_GOOD:
		return LF_MUSIC_PLAYLIST_TEMPLE_GOOD;
	case LF_MUSIC_ENVIRONMENT_TEMPLE_NEUTRAL:
		return LF_MUSIC_PLAYLIST_TEMPLE_NEUTRAL;
	case LF_MUSIC_ENVIRONMENT_TEMPLE_BAD:
		return LF_MUSIC_PLAYLIST_TEMPLE_BAD;
	default:
		return LF_MUSIC_PLAYLIST_NONE;
	}

	/* outside by day: the weather's list */
	switch (weather) {
	case LF_MUSIC_WEATHER_CLOUDY:
		return LF_MUSIC_PLAYLIST_CLOUDY;
	case LF_MUSIC_WEATHER_OVERCAST:
		return LF_MUSIC_PLAYLIST_OVERCAST;
	case LF_MUSIC_WEATHER_RAIN:
		return LF_MUSIC_PLAYLIST_RAIN;
	case LF_MUSIC_WEATHER_SNOW:
		return LF_MUSIC_PLAYLIST_SNOW;
	case LF_MUSIC_WEATHER_SUNNY:
	default:
		return LF_MUSIC_PLAYLIST_SUNNY;
	}
}

/*
 * load_list:
 * One playlist from music.yaml ("playlists/<nick>" or
 * "alternate/<nick>"): the string entries, NULL for none.
 */
static gchar **
load_list(
	LfTables        *tables,
	LfMusicPlaylist  playlist,
	gboolean         alternate
){
	g_autoptr(GVariant) node = NULL;
	g_autofree gchar *path = NULL;
	GPtrArray *songs;
	gsize i;

	if (tables == NULL || playlist == LF_MUSIC_PLAYLIST_NONE)
		return NULL;
	path = g_strdup_printf("%s/%s", alternate ? "alternate" : "playlists",
	                       lf_enum_to_nick(LF_TYPE_MUSIC_PLAYLIST, (gint)playlist));
	node = lf_tables_lookup(tables, "music", path);
	if (node == NULL || !g_variant_is_of_type(node, G_VARIANT_TYPE("av")))
		return NULL;

	songs = g_ptr_array_new();
	for (i = 0; i < g_variant_n_children(node); i++) {
		g_autoptr(GVariant) boxed = NULL;
		g_autoptr(GVariant) value = NULL;

		boxed = g_variant_get_child_value(node, i);
		value = g_variant_get_variant(boxed);
		if (g_variant_is_of_type(value, G_VARIANT_TYPE_STRING))
			g_ptr_array_add(songs, g_variant_dup_string(value, NULL));
	}
	if (songs->len == 0) {
		g_ptr_array_unref(songs);
		return NULL;
	}
	g_ptr_array_add(songs, NULL);
	return (gchar **)g_ptr_array_free(songs, FALSE);
}

const gchar * const *
lf_music_get_playlist_songs(
	LfMusic         *self,
	LfMusicPlaylist  playlist,
	gboolean         alternate
){
	guint a;

	g_return_val_if_fail(LF_IS_MUSIC(self), NULL);

	if ((gint)playlist < 0 || (gint)playlist >= N_PLAYLISTS)
		return NULL;
	a = alternate ? 1 : 0;
	if (!self->lists_loaded[a][playlist]) {
		self->lists[a][playlist] = load_list(self->tables, playlist, alternate);
		self->lists_loaded[a][playlist] = TRUE;
	}
	return (const gchar * const *)self->lists[a][playlist];
}

/* =========================================================================
 * Songs
 * ========================================================================= */

/*
 * emit_song:
 * The hook first (scripts see it before the player switches), then the
 * signal.
 */
static void
emit_song(LfMusic *self)
{
	g_autoptr(LfHookEvent) event = NULL;

	event = lf_hook_event_new(LF_HOOK_MUSIC_CHANGED);
	lf_hook_event_set_string(event, "playlist",
		lf_enum_to_nick(LF_TYPE_MUSIC_PLAYLIST, (gint)self->playlist));
	if (self->song != NULL)
		lf_hook_event_set_string(event, "song", self->song);
	lf_hook_event_set_string(event, "environment",
		lf_enum_to_nick(LF_TYPE_MUSIC_ENVIRONMENT, (gint)self->environment));
	lf_hook_bus_emit(self->hooks, event);

	g_signal_emit(self, signals[SIGNAL_SONG_CHANGED], 0, self->song, self->playlist);
}

/*
 * pick_song:
 * A song of the current playlist drawn from the session's random
 * source, never the song playing while the list has a different one
 * (DFU lists repeat entries to weight them; equal names are skipped
 * together).  Emits when the song changed or @force is set.
 */
static void
pick_song(
	LfMusic   *self,
	LfSession *session,
	gboolean   force
){
	const gchar * const *songs;
	g_autoptr(GPtrArray) candidates = NULL;
	gchar *next;
	guint i;

	songs = lf_music_get_playlist_songs(self, self->playlist, self->alternate);
	next = NULL;
	if (songs != NULL) {
		candidates = g_ptr_array_new();
		for (i = 0; songs[i] != NULL; i++) {
			if (g_strcmp0(songs[i], self->song) != 0)
				g_ptr_array_add(candidates, (gpointer)songs[i]);
		}
		if (candidates->len > 0) {
			gint32 index;

			index = lf_session_random_int_range(session, 0, (gint32)candidates->len);
			next = g_strdup((const gchar *)g_ptr_array_index(candidates, (guint)index));
		} else {
			/* the list has only the song playing */
			next = g_strdup(songs[0]);
		}
	}

	if (!force && g_strcmp0(next, self->song) == 0) {
		g_free(next);
		return;
	}
	g_free(self->song);
	self->song = next;
	emit_song(self);
}

/* "region:location" of the current location, "" without one */
static gchar *
current_location_key(LfWorld *world)
{
	LfLocation *location;
	LfOverworld *overworld;

	if (lf_world_get_space(world) == LF_SPACE_EXTERIOR) {
		overworld = lf_world_get_overworld(world);
		location = overworld != NULL ? lf_overworld_get_current_location(overworld) : NULL;
	} else {
		location = lf_world_get_location(world);
	}
	if (location == NULL)
		return g_strdup("");
	return g_strdup_printf("%u:%u", lf_location_get_region_index(location),
	                       lf_location_get_location_index(location));
}

void
lf_music_update(
	LfMusic   *self,
	LfSession *session,
	gdouble    dt
){
	LfWorld *world;
	LfWorldTime *clock;
	LfMusicPlaylist playlist;
	g_autofree gchar *location_key = NULL;
	gboolean enabled;
	gboolean alternate;
	gboolean night;
	gboolean day_changed;
	gboolean location_changed;
	gboolean list_changed;
	gint64 game_day;

	g_return_if_fail(LF_IS_MUSIC(self));
	g_return_if_fail(LF_IS_SESSION(session));

	/* 0. one check per interval (the first tick checks at once) */
	self->check_timer -= dt;
	if (self->checked && self->check_timer > 0.0)
		return;
	self->check_timer = LF_MUSIC_CHECK_INTERVAL;
	self->checked = TRUE;

	/* 1. the context */
	g_object_get(self->config, "audio-music-enabled", &enabled,
	             "audio-alternate-music", &alternate, NULL);
	world = lf_session_get_world(session);
	clock = lf_session_get_world_time(session);
	self->environment = lf_music_get_environment(session);
	night = clock != NULL && lf_world_time_is_night(clock);
	game_day = clock != NULL ? (gint64)(lf_world_time_to_classic(clock) / 1440u) : 0;
	location_key = world != NULL ? current_location_key(world) : g_strdup("");

	/* 2. the playlist (the weather since the M6 contract applied the M8
	 * travel lane; sunny without one) */
	if (!enabled || world == NULL || lf_world_get_space(world) == LF_SPACE_NONE)
		playlist = LF_MUSIC_PLAYLIST_NONE;
	else
		playlist = lf_music_select_playlist(self->environment,
		                                    lf_session_get_weather(session) != NULL
		                                    ? lf_weather_get_music_weather(lf_session_get_weather(session))
		                                    : LF_MUSIC_WEATHER_SUNNY,
		                                    night, TRUE);

	/* 3. a new song for a new list, a new day or a new location */
	list_changed = playlist != self->playlist || alternate != self->alternate;
	day_changed = self->game_day >= 0 && game_day != self->game_day;
	location_changed = g_strcmp0(location_key, self->location_key) != 0;
	self->playlist = playlist;
	self->alternate = alternate;
	self->game_day = game_day;
	g_free(self->location_key);
	self->location_key = g_steal_pointer(&location_key);

	if (list_changed)
		pick_song(self, session, TRUE);
	else if ((day_changed || location_changed) && playlist != LF_MUSIC_PLAYLIST_NONE)
		pick_song(self, session, FALSE);
}

void
lf_music_song_finished(
	LfMusic   *self,
	LfSession *session
){
	g_return_if_fail(LF_IS_MUSIC(self));
	g_return_if_fail(LF_IS_SESSION(session));

	if (self->playlist == LF_MUSIC_PLAYLIST_NONE)
		return;
	/* the next song, emitted even when the list has only this one */
	pick_song(self, session, TRUE);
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

void
lf_music_play_song(
	LfMusic     *self,
	const gchar *name
){
	g_return_if_fail(LF_IS_MUSIC(self));

	/* a performance names a record the playlists do not draw */
	g_free(self->song);
	self->song = g_strdup(name);
	emit_song(self);
}

LfMusicEnvironment
lf_music_get_current_environment(LfMusic *self)
{
	g_return_val_if_fail(LF_IS_MUSIC(self), LF_MUSIC_ENVIRONMENT_WILDERNESS);

	return self->environment;
}
