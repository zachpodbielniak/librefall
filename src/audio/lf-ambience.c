/*
 * lf-ambience.c - random ambient sound effects
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Ported from Daggerfall Unity's AmbientEffectsPlayer (Assets/Scripts/
 * Game/AmbientEffectsPlayer.cs, Copyright (C) 2009-2023 Daggerfall
 * Workshop, MIT License, original author Gavin Clayton, contributor
 * Allofich) and the preset choice of its WeatherManager.SetAmbientEffects
 * (Assets/Scripts/Game/WeatherManager.cs, same copyright and license).
 * See docs/licenses.org and docs/audio/ambience.org.
 *
 * Every tick: the preset for where and when the player is; when the
 * preset changes the clip list is replaced and a new random wait starts;
 * when the wait runs out one clip of the list plays and the next wait is
 * drawn.  Graveyards outside add their own creepy calls on a second
 * timer.  Waits, clips and positions are drawn from the session's
 * LfRandom, and sounds are requests (lf_session_play_sound()), so
 * headless runs hear the same nothing at the same moments.
 *
 * Deviations from DFU: rain and crickets are loops in DFU; LfSfx plays
 * one-shot voices only, so those presets play their loop clip as a
 * one-shot at each wait instead.  DFU spreads "somewhere around" sounds
 * 10 to 20 m away with a 13 m full-volume radius; LfSfx attenuates every
 * positional sound linearly from 1 to 30 m, so the clips are placed 4 to
 * 8 m away to keep their loudness.  The water sounds (block water level)
 * and the lightning flashes are not ported.
 */

#include "librefall.h"
#include "audio/lf-ambience-private.h"

#include <math.h>

/* DAGGER.SND clip indices (DFU SoundClips; names in lf-sound-clips.c) */
#define CLIP_AMBIENT_CRICKETS          (6)
#define CLIP_AMBIENT_CREEPY_BIRD_CALL  (14)
#define CLIP_AMBIENT_DRIP_SHORT        (63)
#define CLIP_AMBIENT_DRIP_LONG         (64)
#define CLIP_AMBIENT_WIND_MOAN         (65)
#define CLIP_AMBIENT_WIND_MOAN_DEEP    (66)
#define CLIP_AMBIENT_DOOR_OPEN         (67)
#define CLIP_AMBIENT_GRIND             (68)
#define CLIP_AMBIENT_STRUMMING         (69)
#define CLIP_AMBIENT_WIND_BLOW1        (70)
#define CLIP_AMBIENT_WIND_BLOW1A       (71)
#define CLIP_AMBIENT_WIND_BLOW1B       (72)
#define CLIP_AMBIENT_MONSTER_ROAR      (73)
#define CLIP_AMBIENT_GOLD_PIECES       (74)
#define CLIP_AMBIENT_BIRD_CALL         (75)
#define CLIP_AMBIENT_DOOR_CLOSE        (76)
#define CLIP_AMBIENT_DISTANT_HOWL      (113)
#define CLIP_STORM_LIGHTNING_SHORT     (348)
#define CLIP_STORM_LIGHTNING_THUNDER   (349)
#define CLIP_STORM_THUNDER_ROLL        (350)
#define CLIP_AMBIENT_RAINING           (389)
#define CLIP_BIRD_CALL1                (437)
#define CLIP_BIRD_CALL2                (438)

/* AmbientEffectsPlayer.CemeteryMinWaitTime / CemeteryMaxWaitTime */
#define CEMETERY_MIN_INTERVAL (1.0)
#define CEMETERY_MAX_INTERVAL (80.0)

/* distance of "somewhere around" sounds, metres (see the header note) */
#define AROUND_MIN_DISTANCE   (4.0)
#define AROUND_MAX_DISTANCE   (8.0)

/* AmbientEffectsPlayer.ApplyPresets: the one-shots of each preset */
static const gint dungeon_clips[] = {
	CLIP_AMBIENT_DRIP_SHORT, CLIP_AMBIENT_DRIP_LONG, CLIP_AMBIENT_WIND_MOAN,
	CLIP_AMBIENT_WIND_MOAN_DEEP, CLIP_AMBIENT_DOOR_OPEN, CLIP_AMBIENT_GRIND,
	CLIP_AMBIENT_STRUMMING, CLIP_AMBIENT_WIND_BLOW1, CLIP_AMBIENT_WIND_BLOW1A,
	CLIP_AMBIENT_WIND_BLOW1B, CLIP_AMBIENT_MONSTER_ROAR, CLIP_AMBIENT_GOLD_PIECES,
	CLIP_AMBIENT_BIRD_CALL, CLIP_AMBIENT_DOOR_CLOSE
};
static const gint storm_clips[] = {
	CLIP_STORM_LIGHTNING_SHORT, CLIP_STORM_LIGHTNING_THUNDER, CLIP_STORM_THUNDER_ROLL
};
static const gint sunny_day_clips[] = { CLIP_BIRD_CALL1, CLIP_BIRD_CALL2 };
static const gint rain_clips[] = { CLIP_AMBIENT_RAINING };
static const gint clear_night_clips[] = { CLIP_AMBIENT_CRICKETS };
static const gint cemetery_clips[] = {
	CLIP_AMBIENT_DISTANT_HOWL, CLIP_AMBIENT_CREEPY_BIRD_CALL, CLIP_AMBIENT_CREEPY_BIRD_CALL
};

struct _LfAmbience {
	GObject          parent_instance;

	LfConfig        *config;
	LfAmbientPreset  preset;
	guint            played;
	gdouble          wait;            /* seconds until the next clip */
	gboolean         waiting;         /* a wait was drawn for this preset */
	gdouble          cemetery_wait;   /* seconds until the next graveyard call */
	gboolean         cemetery;        /* outside at a graveyard */
};

G_DEFINE_FINAL_TYPE(LfAmbience, lf_ambience, G_TYPE_OBJECT)

static void
lf_ambience_dispose(GObject *object)
{
	LfAmbience *self;

	self = LF_AMBIENCE(object);
	g_clear_object(&self->config);

	G_OBJECT_CLASS(lf_ambience_parent_class)->dispose(object);
}

static void
lf_ambience_class_init(LfAmbienceClass *klass)
{
	G_OBJECT_CLASS(klass)->dispose = lf_ambience_dispose;
}

static void
lf_ambience_init(LfAmbience *self)
{
	self->preset = LF_AMBIENT_PRESET_NONE;
	self->played = 0;
	self->wait = 0.0;
	self->waiting = FALSE;
	self->cemetery_wait = 0.0;
	self->cemetery = FALSE;
}

LfAmbience *
lf_ambience_new(LfConfig *config)
{
	LfAmbience *self;

	g_return_val_if_fail(LF_IS_CONFIG(config), NULL);

	self = (LfAmbience *)g_object_new(LF_TYPE_AMBIENCE, NULL);
	self->config = (LfConfig *)g_object_ref(config);
	return self;
}

/*
 * lf_ambience_select_preset:
 * Dungeons have their own preset (DFU sets it on the dungeon's player);
 * outside, WeatherManager.SetAmbientEffects: rain, storm (the session's
 * #LfWeather), else day or night.  Building
 * interiors are quiet.
 */
LfAmbientPreset
lf_ambience_select_preset(LfSession *session)
{
	LfWorld *world;
	LfWorldTime *clock;

	g_return_val_if_fail(LF_IS_SESSION(session), LF_AMBIENT_PRESET_NONE);

	world = lf_session_get_world(session);
	if (world == NULL)
		return LF_AMBIENT_PRESET_NONE;

	switch (lf_world_get_space(world)) {
	case LF_SPACE_DUNGEON:
		return LF_AMBIENT_PRESET_DUNGEON;
	case LF_SPACE_EXTERIOR:
		clock = lf_session_get_world_time(session);
		/* the weather's rain and storm presets (M8 travel lane) */
		if (lf_session_get_weather(session) != NULL)
			return lf_weather_get_ambient_preset(lf_session_get_weather(session),
			                                     clock == NULL || lf_world_time_is_day(clock));
		if (clock != NULL && lf_world_time_is_day(clock))
			return LF_AMBIENT_PRESET_SUNNY_DAY;
		if (clock != NULL && lf_world_time_is_night(clock))
			return LF_AMBIENT_PRESET_CLEAR_NIGHT;
		return LF_AMBIENT_PRESET_NONE;
	case LF_SPACE_INTERIOR:
	case LF_SPACE_NONE:
	default:
		return LF_AMBIENT_PRESET_NONE;
	}
}

/* the one-shot list of a preset */
static const gint *
preset_clips(
	LfAmbientPreset  preset,
	guint           *n_clips
){
	switch (preset) {
	case LF_AMBIENT_PRESET_DUNGEON:
		*n_clips = G_N_ELEMENTS(dungeon_clips);
		return dungeon_clips;
	case LF_AMBIENT_PRESET_STORM:
		*n_clips = G_N_ELEMENTS(storm_clips);
		return storm_clips;
	case LF_AMBIENT_PRESET_SUNNY_DAY:
		*n_clips = G_N_ELEMENTS(sunny_day_clips);
		return sunny_day_clips;
	case LF_AMBIENT_PRESET_RAIN:
		*n_clips = G_N_ELEMENTS(rain_clips);
		return rain_clips;
	case LF_AMBIENT_PRESET_CLEAR_NIGHT:
		*n_clips = G_N_ELEMENTS(clear_night_clips);
		return clear_night_clips;
	case LF_AMBIENT_PRESET_NONE:
	default:
		*n_clips = 0;
		return NULL;
	}
}

/*
 * draw_wait:
 * System.Random.Next (min, max): whole seconds in [min, max).
 */
static gdouble
draw_wait(
	LfSession *session,
	gdouble    min,
	gdouble    max
){
	return (gdouble)lf_session_random_int_range(session, (gint32)min, (gint32)max);
}

/*
 * play_around:
 * PlaySomewhereAround: a random direction on the unit sphere, a random
 * distance (squared-uniform as DFU draws it) from the player's eyes.
 */
static void
play_around(
	LfAmbience *self,
	LfSession  *session,
	gint        clip
){
	gfloat position[3];
	gdouble z;
	gdouble angle;
	gdouble ring;
	gdouble distance;
	gdouble min_sq;
	gdouble max_sq;

	lf_session_get_player_position(session, position);
	z = 2.0 * lf_session_random_double(session) - 1.0;
	angle = 2.0 * G_PI * lf_session_random_double(session);
	min_sq = AROUND_MIN_DISTANCE * AROUND_MIN_DISTANCE;
	max_sq = AROUND_MAX_DISTANCE * AROUND_MAX_DISTANCE;
	distance = sqrt(min_sq + (max_sq - min_sq) * lf_session_random_double(session));
	ring = sqrt(MAX(0.0, 1.0 - z * z));

	position[0] += (gfloat)(ring * cos(angle) * distance);
	position[1] += (gfloat)(z * distance) + LF_CAMERA_RIG_EYE_HEIGHT;
	position[2] += (gfloat)(ring * sin(angle) * distance);
	lf_session_play_sound(session, clip, position, 1.0f);
	self->played++;
}

/* a flat (non-positional) sound: thunder on the horizon, the rain */
static void
play_flat(
	LfAmbience *self,
	LfSession  *session,
	gint        clip
){
	lf_session_play_sound(session, clip, NULL, 1.0f);
	self->played++;
}

/* AmbientEffectsPlayer.PlayEffects */
static void
play_effect(
	LfAmbience *self,
	LfSession  *session
){
	const gint *clips;
	guint n;
	gint clip;

	clips = preset_clips(self->preset, &n);
	if (clips == NULL || n == 0)
		return;
	clip = clips[lf_session_random_int_range(session, 0, (gint32)n)];

	switch (self->preset) {
	case LF_AMBIENT_PRESET_STORM:
		/* M14 U14.2: with weather.thunder-delay the storm's bolts bring
		 * their own thunder; the random claps would double it */
		if (self->config != NULL) {
			gboolean delayed;

			delayed = FALSE;
			g_object_get(self->config, "weather-thunder-delay", &delayed, NULL);
			if (delayed)
				return;
		}
		play_flat(self, session, clip);
		break;
	case LF_AMBIENT_PRESET_RAIN:
		play_flat(self, session, clip);
		break;
	case LF_AMBIENT_PRESET_DUNGEON:
		/* doNotPlayInCastle: the castle halls are quiet */
		if (lf_music_get_current_environment(lf_session_get_music(session)) ==
		    LF_MUSIC_ENVIRONMENT_CASTLE)
			return;
		play_around(self, session, clip);
		break;
	default:
		play_around(self, session, clip);
		break;
	}
}

void
lf_ambience_update(
	LfAmbience *self,
	LfSession  *session,
	gdouble     dt
){
	LfAmbientPreset preset;
	LfWorld *world;
	gboolean cemetery;

	g_return_if_fail(LF_IS_AMBIENCE(self));
	g_return_if_fail(LF_IS_SESSION(session));

	/* 1. a new preset: new clips, a new wait (StartWaiting) */
	preset = lf_ambience_select_preset(session);
	if (preset != self->preset || !self->waiting) {
		self->preset = preset;
		self->waiting = preset != LF_AMBIENT_PRESET_NONE;
		if (self->waiting)
			self->wait = draw_wait(session, LF_AMBIENCE_MIN_INTERVAL, LF_AMBIENCE_MAX_INTERVAL);
	}

	/* 2. the preset's clips */
	if (self->waiting) {
		self->wait -= dt;
		if (self->wait <= 0.0) {
			play_effect(self, session);
			self->wait = draw_wait(session, LF_AMBIENCE_MIN_INTERVAL, LF_AMBIENCE_MAX_INTERVAL);
		}
	}

	/* 3. outside at a graveyard: the creepy calls on their own timer */
	world = lf_session_get_world(session);
	cemetery = world != NULL && lf_world_get_space(world) == LF_SPACE_EXTERIOR &&
	           lf_music_get_current_environment(lf_session_get_music(session)) ==
	           LF_MUSIC_ENVIRONMENT_GRAVEYARD;
	if (cemetery && !self->cemetery)
		self->cemetery_wait = draw_wait(session, CEMETERY_MIN_INTERVAL, CEMETERY_MAX_INTERVAL);
	self->cemetery = cemetery;
	if (cemetery) {
		self->cemetery_wait -= dt;
		if (self->cemetery_wait <= 0.0) {
			play_around(self, session,
			            cemetery_clips[lf_session_random_int_range(session, 0,
			                           (gint32)G_N_ELEMENTS(cemetery_clips))]);
			self->cemetery_wait = draw_wait(session, CEMETERY_MIN_INTERVAL,
			                                CEMETERY_MAX_INTERVAL);
		}
	}
}

/* lf_ambience_clip_is_ambient: every preset's list and the graveyard calls */
gboolean
lf_ambience_clip_is_ambient(gint clip)
{
	static const LfAmbientPreset presets[] = {
		LF_AMBIENT_PRESET_DUNGEON, LF_AMBIENT_PRESET_STORM, LF_AMBIENT_PRESET_RAIN,
		LF_AMBIENT_PRESET_SUNNY_DAY, LF_AMBIENT_PRESET_CLEAR_NIGHT
	};
	const gint *clips;
	guint n;
	guint i;
	guint k;

	for (i = 0; i < G_N_ELEMENTS(presets); i++) {
		clips = preset_clips(presets[i], &n);
		for (k = 0; clips != NULL && k < n; k++)
			if (clips[k] == clip)
				return TRUE;
	}
	for (k = 0; k < G_N_ELEMENTS(cemetery_clips); k++)
		if (cemetery_clips[k] == clip)
			return TRUE;
	/* M8 (U8.8): the animals near the player are ambient too */
	return lf_animal_sound_is_animal_clip(clip);
}

LfAmbientPreset
lf_ambience_get_preset(LfAmbience *self)
{
	g_return_val_if_fail(LF_IS_AMBIENCE(self), LF_AMBIENT_PRESET_NONE);

	return self->preset;
}

guint
lf_ambience_get_played_count(LfAmbience *self)
{
	g_return_val_if_fail(LF_IS_AMBIENCE(self), 0);

	return self->played;
}
