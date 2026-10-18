/*
 * lf-sound-beds.c - layered ambient loops per environment
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M14 (U14.6).  The environment law (lf_sound_beds_compute_levels())
 * turns the place, the time, the season, the weather and the wind into
 * a level per group; the post-update fades every layer of the two
 * LrgSoundBed to its group's level times its own, and low-passes the
 * outdoor bed while the player is indoors (the wind and rain heard
 * through the walls).  The clips are DAGGER.SND's (or a pack's loose
 * replacement); the layers, gaps and levels are
 * data/tables/sound-beds.yaml.  See docs/audio/sound-beds.org.
 */

#include "librefall.h"

#include <string.h>

#define BEDS_DATA_KEY   "lf-sound-beds"
#define BEDS_HOOK_OWNER "sound-beds"
#define TABLE           "sound-beds"

/* the outdoor bed's low-pass while nothing muffles it */
#define OPEN_CUTOFF (LRG_LOW_PASS_OPEN)

/* one loaded layer */
typedef struct {
	gchar           *name;
	LrgSoundBed     *bed;     /* borrowed: one of the two */
	LfSoundBedGroup  group;
	gfloat           level;
} Layer;

struct _LfSoundBeds {
	GObject          parent_instance;

	LfSession       *session;   /* weak */
	LfHookBus       *hooks;     /* owned, nullable */
	gchar           *owner;
	LfConfig        *config;    /* owned */
	LfTables        *tables;    /* owned */

	LrgSoundBed     *outdoor;   /* owned */
	LrgSoundBed     *local;     /* owned */
	LrgLowPass      *muffle;    /* owned, on the outdoor bed */
	GArray          *layers;    /* Layer */

	gfloat           wind;      /* < 0: the weather's */
	gdouble          fade;
	gfloat           muffled_cutoff;
	LfSoundBedLevels levels;
	gboolean         applied;   /* the levels were applied once */
};

G_DEFINE_FINAL_TYPE(LfSoundBeds, lf_sound_beds, G_TYPE_OBJECT)

G_DEFINE_ENUM_TYPE(LfSoundBedGroup, lf_sound_bed_group,
	G_DEFINE_ENUM_VALUE(LF_SOUND_BED_GROUP_WIND, "wind"),
	G_DEFINE_ENUM_VALUE(LF_SOUND_BED_GROUP_RAIN, "rain"),
	G_DEFINE_ENUM_VALUE(LF_SOUND_BED_GROUP_FOREST_DAY, "forest-day"),
	G_DEFINE_ENUM_VALUE(LF_SOUND_BED_GROUP_FOREST_NIGHT, "forest-night"),
	G_DEFINE_ENUM_VALUE(LF_SOUND_BED_GROUP_TOWN, "town"),
	G_DEFINE_ENUM_VALUE(LF_SOUND_BED_GROUP_DUNGEON_DRIPS, "dungeon-drips"),
	G_DEFINE_ENUM_VALUE(LF_SOUND_BED_GROUP_DUNGEON_WIND, "dungeon-wind"))

/* ---------------------------------------------------------------- */
/* the environment law                                                */
/* ---------------------------------------------------------------- */

static gdouble
table_double(
	LfTables    *tables,
	const gchar *path,
	gdouble      fallback
){
	gdouble value;

	if (tables != NULL && lf_tables_lookup_double(tables, TABLE, path, &value))
		return value;
	return fallback;
}

/* the nick of a weather ("thunder") */
static const gchar *
weather_nick(LfWeatherType weather)
{
	GEnumClass *klass;
	GEnumValue *value;
	const gchar *nick;

	klass = (GEnumClass *)g_type_class_ref(LF_TYPE_WEATHER_TYPE);
	value = g_enum_get_value(klass, (gint)weather);
	nick = value != NULL ? value->value_nick : "sunny";
	g_type_class_unref(klass);
	return nick;
}

gfloat
lf_sound_beds_wind_for_weather(
	LfTables      *tables,
	LfWeatherType  weather
){
	g_autofree gchar *path = NULL;

	g_return_val_if_fail(tables == NULL || LF_IS_TABLES(tables), 0.2f);

	path = g_strdup_printf("wind/%s", weather_nick(weather));
	return (gfloat)CLAMP(table_double(tables, path, 0.2), 0.0, 1.0);
}

/* the rain's loudness for a weather (0 without rain) */
static gfloat
rain_for_weather(
	LfTables      *tables,
	LfWeatherType  weather
){
	g_autofree gchar *path = NULL;

	path = g_strdup_printf("rain/%s", weather_nick(weather));
	return (gfloat)CLAMP(table_double(tables, path, 0.0), 0.0, 1.0);
}

void
lf_sound_beds_compute_levels(
	LfSession        *session,
	gfloat            wind,
	LfSoundBedLevels *out
){
	LfTables *tables;
	LfWorld *world;
	LfWeather *weather;
	LfWeatherType type;
	LfWorldTime *time;
	gboolean day;
	gboolean winter;
	gfloat rain;
	gfloat muffled_gain;

	g_return_if_fail(LF_IS_SESSION(session));
	g_return_if_fail(out != NULL);

	memset(out, 0, sizeof(*out));
	tables = lf_session_get_tables(session);
	world = lf_session_get_world(session);
	weather = lf_session_get_weather(session);
	type = weather != NULL ? lf_weather_get_weather(weather) : LF_WEATHER_TYPE_SUNNY;
	if (wind < 0.0f)
		wind = lf_sound_beds_wind_for_weather(tables, type);
	out->wind = CLAMP(wind, 0.0f, 1.0f);
	rain = rain_for_weather(tables, type);
	time = lf_session_get_world_time(session);
	day = time != NULL && lf_world_time_get_hour(time) >= 6 && lf_world_time_get_hour(time) < 18;
	winter = time != NULL && lf_world_time_get_season(time) == LF_WORLD_SEASON_WINTER;
	muffled_gain = (gfloat)CLAMP(table_double(tables, "muffled-gain", 0.55), 0.0, 1.0);

	switch (world != NULL ? lf_world_get_space(world) : LF_SPACE_NONE) {
	case LF_SPACE_EXTERIOR: {
		gboolean town;

		town = lf_music_get_environment(session) == LF_MUSIC_ENVIRONMENT_CITY;
		out->group[LF_SOUND_BED_GROUP_WIND] = out->wind;
		out->group[LF_SOUND_BED_GROUP_RAIN] = rain;
		if (day && town)
			out->group[LF_SOUND_BED_GROUP_TOWN] = 1.0f;
		if (day && !town && !winter && rain <= 0.0f)
			out->group[LF_SOUND_BED_GROUP_FOREST_DAY] = 1.0f;
		if (!day && !winter && rain <= 0.0f)
			out->group[LF_SOUND_BED_GROUP_FOREST_NIGHT] = 1.0f;
		break;
	}
	case LF_SPACE_INTERIOR:
		/* the weather through the walls */
		out->muffled = TRUE;
		out->group[LF_SOUND_BED_GROUP_WIND] = out->wind * muffled_gain;
		out->group[LF_SOUND_BED_GROUP_RAIN] = rain * muffled_gain;
		break;
	case LF_SPACE_DUNGEON:
		out->muffled = TRUE;
		out->group[LF_SOUND_BED_GROUP_DUNGEON_DRIPS] = 1.0f;
		out->group[LF_SOUND_BED_GROUP_DUNGEON_WIND] = 1.0f;
		break;
	case LF_SPACE_NONE:
	default:
		break;
	}
}

/* ---------------------------------------------------------------- */
/* layers                                                             */
/* ---------------------------------------------------------------- */

static void
layer_clear(gpointer data)
{
	Layer *layer = data;

	g_free(layer->name);
}

/* the WAV of a layer: the pack's file first, then the DAGGER.SND clip */
static GBytes *
layer_wav(
	LfSoundBeds    *self,
	LfSoundLibrary *library,
	guint           index
){
	g_autofree gchar *pack_path = g_strdup_printf("layers/%u/pack", index);
	g_autofree gchar *clip_path = g_strdup_printf("layers/%u/clip", index);
	g_autofree gchar *pack = NULL;
	GBytes *wav;
	gint64 clip;

	pack = lf_tables_lookup_string(self->tables, TABLE, pack_path);
	if (pack != NULL) {
		gint named = lf_sound_library_find_named_clip(library, pack);

		wav = named >= 0 ? lf_sound_library_get_wav(library, named, NULL) : NULL;
		if (wav != NULL)
			return wav;
	}
	if (!lf_tables_lookup_int(self->tables, TABLE, clip_path, &clip) || clip < 0 || clip > G_MAXINT)
		return NULL;
	return lf_sound_library_get_wav(library, (gint)clip, NULL);
}

/* one layer of the table into its bed; FALSE when it cannot play */
static gboolean
load_layer(
	LfSoundBeds    *self,
	LfSoundLibrary *library,
	guint           index,
	const gchar    *name
){
	g_autofree gchar *bed_path = g_strdup_printf("layers/%u/bed", index);
	g_autofree gchar *group_path = g_strdup_printf("layers/%u/group", index);
	g_autofree gchar *level_path = g_strdup_printf("layers/%u/level", index);
	g_autofree gchar *min_path = g_strdup_printf("layers/%u/scatter/0", index);
	g_autofree gchar *max_path = g_strdup_printf("layers/%u/scatter/1", index);
	g_autofree gchar *bed_name = NULL;
	g_autofree gchar *group_name = NULL;
	g_autoptr(GBytes) wav = NULL;
	g_autoptr(LrgWaveData) wave = NULL;
	g_autoptr(GError) error = NULL;
	const guint8 *data;
	gsize size;
	gint group;
	gdouble min_gap;
	gdouble max_gap;
	Layer layer;

	bed_name = lf_tables_lookup_string(self->tables, TABLE, bed_path);
	group_name = lf_tables_lookup_string(self->tables, TABLE, group_path);
	if (group_name == NULL || !lf_enum_from_nick(LF_TYPE_SOUND_BED_GROUP, group_name, &group)) {
		g_warning("sound beds: layer %s has no known group", name);
		return FALSE;
	}

	wav = layer_wav(self, library, index);
	if (wav == NULL)
		return FALSE;
	data = (const guint8 *)g_bytes_get_data(wav, &size);
	wave = size > LF_SND_WAV_HEADER_SIZE ? lrg_wave_data_new_from_memory(".wav", data, size, &error) : NULL;
	if (wave == NULL || !lrg_wave_data_is_valid(wave)) {
		g_debug("sound beds: layer %s cannot play: %s", name, error != NULL ? error->message : "no samples");
		return FALSE;
	}

	memset(&layer, 0, sizeof(layer));
	layer.bed = g_strcmp0(bed_name, "outdoor") == 0 ? self->outdoor : self->local;
	if (!lrg_sound_bed_add_layer(layer.bed, name, wave, &error)) {
		g_warning("sound beds: layer %s: %s", name, error->message);
		return FALSE;
	}
	min_gap = table_double(self->tables, min_path, 0.0);
	max_gap = table_double(self->tables, max_path, min_gap);
	if (max_gap > 0.0)
		(void)lrg_sound_bed_set_scatter(layer.bed, name, min_gap, max_gap);
	layer.name = g_strdup(name);
	layer.group = (LfSoundBedGroup)group;
	layer.level = (gfloat)CLAMP(table_double(self->tables, level_path, 0.5), 0.0, 1.0);
	g_array_append_val(self->layers, layer);
	return TRUE;
}

/* drops every layer from both beds */
static void
unload_layers(LfSoundBeds *self)
{
	guint i;

	for (i = 0; i < self->layers->len; i++) {
		Layer *layer = &g_array_index(self->layers, Layer, i);

		(void)lrg_sound_bed_remove_layer(layer->bed, layer->name);
	}
	g_array_set_size(self->layers, 0);
}

void
lf_sound_beds_set_library(
	LfSoundBeds    *self,
	LfSoundLibrary *library
){
	guint i;

	g_return_if_fail(LF_IS_SOUND_BEDS(self));
	g_return_if_fail(library == NULL || LF_IS_SOUND_LIBRARY(library));

	unload_layers(self);
	self->applied = FALSE;
	if (library == NULL)
		return;
	for (i = 0;; i++) {
		g_autofree gchar *path = g_strdup_printf("layers/%u/name", i);
		g_autofree gchar *name = lf_tables_lookup_string(self->tables, TABLE, path);

		if (name == NULL)
			break;
		(void)load_layer(self, library, i, name);
	}
	g_debug("sound beds: %u layers", self->layers->len);
}

/* ---------------------------------------------------------------- */
/* updating                                                           */
/* ---------------------------------------------------------------- */

/* the beds' gain: audio.sound-bed-volume x sfx x master */
static gfloat
configured_volume(LfSoundBeds *self)
{
	gdouble bed;
	gdouble sfx;
	gdouble master;

	g_object_get(self->config, "audio-sound-bed-volume", &bed, "audio-sfx-volume", &sfx,
	             "audio-master-volume", &master, NULL);
	return (gfloat)CLAMP(bed * sfx * master, 0.0, 1.0);
}

/*
 * current_wind:
 * M14 integration (U14.2 x U14.6): the wind bed's strength.  A strength
 * set with lf_sound_beds_set_wind_strength() wins; otherwise, with
 * weather.wind on and the session's atmosphere attached, the day's wind
 * of lf_atmosphere_get_wind() (the one the flora sways in); otherwise -1:
 * the weather's table wind.
 */
static gfloat
current_wind(LfSoundBeds *self)
{
	LfAtmosphere *atmosphere;
	LfWorldTime *clock;
	gboolean daily;
	gfloat strength;

	if (self->wind >= 0.0f)
		return self->wind;
	daily = FALSE;
	g_object_get(self->config, "weather-wind", &daily, NULL);
	atmosphere = lf_atmosphere_get_for_session(self->session);
	clock = lf_session_get_world_time(self->session);
	if (!daily || atmosphere == NULL || clock == NULL)
		return -1.0f;
	strength = 0.0f;
	lf_atmosphere_get_wind(atmosphere, (gint64)(lf_world_time_to_classic(clock) / 1440u), NULL, NULL,
	                       &strength);
	return CLAMP(strength, 0.0f, 1.0f);
}

void
lf_sound_beds_update(LfSoundBeds *self)
{
	gboolean enabled;
	gfloat volume;
	guint i;

	g_return_if_fail(LF_IS_SOUND_BEDS(self));

	if (self->session == NULL)
		return;
	g_object_get(self->config, "audio-sound-beds", &enabled, NULL);
	if (enabled)
		lf_sound_beds_compute_levels(self->session, current_wind(self), &self->levels);
	else
		memset(&self->levels, 0, sizeof(self->levels));

	/* the first application is at once (a new place starts in it) */
	for (i = 0; i < self->layers->len; i++) {
		Layer *layer = &g_array_index(self->layers, Layer, i);

		(void)lrg_sound_bed_set_level(layer->bed, layer->name,
		                              self->levels.group[layer->group] * layer->level,
		                              self->applied ? self->fade : 0.0);
	}
	self->applied = TRUE;
	lrg_low_pass_set_cutoff(self->muffle, self->levels.muffled ? self->muffled_cutoff : OPEN_CUTOFF);
	volume = configured_volume(self);
	lrg_sound_bed_set_volume(self->outdoor, volume);
	lrg_sound_bed_set_volume(self->local, volume);

	lrg_sound_bed_update(self->outdoor);
	lrg_sound_bed_update(self->local);
}

static gboolean
on_post_update(
	LfHookEvent *event,
	gpointer     user_data
){
	(void)event;
	lf_sound_beds_update(LF_SOUND_BEDS(user_data));
	return FALSE;
}

/* ---------------------------------------------------------------- */
/* GObject                                                            */
/* ---------------------------------------------------------------- */

static void
lf_sound_beds_dispose(GObject *object)
{
	LfSoundBeds *self;

	self = LF_SOUND_BEDS(object);
	if (self->hooks != NULL) {
		lf_hook_bus_disconnect_owner(self->hooks, self->owner);
		g_clear_object(&self->hooks);
	}
	if (self->session != NULL) {
		g_object_remove_weak_pointer(G_OBJECT(self->session), (gpointer *)&self->session);
		self->session = NULL;
	}
	if (self->outdoor != NULL)
		lrg_sound_bed_stop_stream(self->outdoor);
	if (self->local != NULL)
		lrg_sound_bed_stop_stream(self->local);
	g_clear_object(&self->muffle);
	g_clear_object(&self->outdoor);
	g_clear_object(&self->local);
	g_clear_object(&self->tables);
	g_clear_object(&self->config);
	G_OBJECT_CLASS(lf_sound_beds_parent_class)->dispose(object);
}

static void
lf_sound_beds_finalize(GObject *object)
{
	LfSoundBeds *self;

	self = LF_SOUND_BEDS(object);
	g_array_unref(self->layers);
	g_free(self->owner);
	G_OBJECT_CLASS(lf_sound_beds_parent_class)->finalize(object);
}

static void
lf_sound_beds_class_init(LfSoundBedsClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_sound_beds_dispose;
	object_class->finalize = lf_sound_beds_finalize;
}

static void
lf_sound_beds_init(LfSoundBeds *self)
{
	self->layers = g_array_new(FALSE, TRUE, sizeof(Layer));
	g_array_set_clear_func(self->layers, layer_clear);
	self->wind = -1.0f;
}

LfSoundBeds *
lf_sound_beds_attach(LfSession *session)
{
	LfSoundBeds *self;
	guint rate;

	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	self = lf_sound_beds_get_for_session(session);
	if (self != NULL)
		return self;

	self = (LfSoundBeds *)g_object_new(LF_TYPE_SOUND_BEDS, NULL);
	self->session = session;
	g_object_add_weak_pointer(G_OBJECT(session), (gpointer *)&self->session);
	self->config = (LfConfig *)g_object_ref(lf_session_get_config(session));
	self->tables = (LfTables *)g_object_ref(lf_session_get_tables(session));
	self->fade = MAX(table_double(self->tables, "fade", 2.5), 0.0);
	self->muffled_cutoff = (gfloat)table_double(self->tables, "muffled-cutoff", 500.0);
	rate = (guint)CLAMP(table_double(self->tables, "rate", 44100.0), 8000.0, 192000.0);
	self->outdoor = lrg_sound_bed_new(rate);
	self->local = lrg_sound_bed_new(rate);
	/* their own scatter stream: the ambience never moves gameplay's dice */
	lrg_sound_bed_set_seed(self->outdoor, lf_session_get_seed(session) ^ 0x4f757464u);
	lrg_sound_bed_set_seed(self->local, lf_session_get_seed(session) ^ 0x4c6f636cu);
	self->muffle = lrg_low_pass_new(OPEN_CUTOFF);
	lrg_low_pass_set_glide(self->muffle, 0.3f);
	lrg_audio_effect_chain_add(lrg_sound_bed_get_effects(self->outdoor), LRG_AUDIO_EFFECT(self->muffle));
	g_object_set_data_full(G_OBJECT(session), BEDS_DATA_KEY, self, g_object_unref);

	if (lf_session_get_hooks(session) != NULL) {
		self->hooks = (LfHookBus *)g_object_ref(lf_session_get_hooks(session));
		self->owner = g_strdup_printf("%s:%p", BEDS_HOOK_OWNER, (gpointer)self);
		lf_hook_bus_connect_full(self->hooks, LF_HOOK_POST_UPDATE, self->owner, on_post_update,
		                         self, NULL, 0);
	}
	return self;
}

LfSoundBeds *
lf_sound_beds_get_for_session(LfSession *session)
{
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	return (LfSoundBeds *)g_object_get_data(G_OBJECT(session), BEDS_DATA_KEY);
}

void
lf_sound_beds_set_wind_strength(
	LfSoundBeds *self,
	gfloat       strength
){
	g_return_if_fail(LF_IS_SOUND_BEDS(self));

	self->wind = strength < 0.0f ? -1.0f : MIN(strength, 1.0f);
}

gfloat
lf_sound_beds_get_wind_strength(LfSoundBeds *self)
{
	g_return_val_if_fail(LF_IS_SOUND_BEDS(self), -1.0f);

	return self->wind;
}

void
lf_sound_beds_get_levels(
	LfSoundBeds      *self,
	LfSoundBedLevels *out
){
	g_return_if_fail(LF_IS_SOUND_BEDS(self));
	g_return_if_fail(out != NULL);

	*out = self->levels;
}

LrgSoundBed *
lf_sound_beds_get_outdoor(LfSoundBeds *self)
{
	g_return_val_if_fail(LF_IS_SOUND_BEDS(self), NULL);

	return self->outdoor;
}

LrgSoundBed *
lf_sound_beds_get_local(LfSoundBeds *self)
{
	g_return_val_if_fail(LF_IS_SOUND_BEDS(self), NULL);

	return self->local;
}

guint
lf_sound_beds_get_layer_count(LfSoundBeds *self)
{
	g_return_val_if_fail(LF_IS_SOUND_BEDS(self), 0);

	return self->layers->len;
}

gboolean
lf_sound_beds_start(
	LfSoundBeds  *self,
	GError      **error
){
	g_return_val_if_fail(LF_IS_SOUND_BEDS(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (!lrg_sound_bed_start_stream(self->outdoor, error))
		return FALSE;
	if (!lrg_sound_bed_start_stream(self->local, error)) {
		lrg_sound_bed_stop_stream(self->outdoor);
		return FALSE;
	}
	return TRUE;
}

void
lf_sound_beds_stop(LfSoundBeds *self)
{
	g_return_if_fail(LF_IS_SOUND_BEDS(self));

	lrg_sound_bed_stop_stream(self->outdoor);
	lrg_sound_bed_stop_stream(self->local);
}
