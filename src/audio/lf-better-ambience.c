/*
 * lf-better-ambience.c - reverb zones, underwater low-pass, dungeon fog
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M14 (U14.6).  Ports Better Ambience 0.1.4 (MIT License, Copyright (c)
 * 2020 Josh Steinhauer; https://github.com/joshcamas/daggerfall-unity-mods):
 *
 *   - ReverbMod.UpdateReverbZone: a reverb zone around the player inside
 *     dungeons whose preset follows the "Dungeon Reverb" level (Low:
 *     Cave, Medium: Stoneroom, High: Quarry), switched on the transition;
 *   - FoggyDungeonsMod.EnableDungeonFog / DisableDungeonFog: a linear fog
 *     of a random colour (times the darkness) with a random start and
 *     distance per dungeon, seeded by the dungeon's name, none in a
 *     city's castle.
 *
 * librefall extends the reverb to every space (rooms, halls, caves, under
 * water: LfReverbZone) and adds the underwater low-pass; Unity's
 * AudioReverbZone and its presets are replaced by libregnum's LrgReverb
 * and its presets (the values are libregnum's).  The mod's ambient
 * trilight tint ("Dungeon Lighting"), camera shake and rain particles are
 * not part of this port.  See docs/audio/better-ambience.org.
 */

#include "librefall.h"

#include <string.h>

#include "world/lf-lighting-private.h"

#define AMBIENCE_DATA_KEY   "lf-better-ambience"
#define AMBIENCE_HOOK_OWNER "better-ambience"

/* Better Ambience's "dungeonDarkness" default */
#define FOG_DARKNESS (1.0f)

struct _LfBetterAmbience {
	GObject              parent_instance;

	LfSession           *session;  /* weak */
	LfHookBus           *hooks;    /* owned, nullable */
	gchar               *owner;
	LfConfig            *config;   /* owned */

	LrgAudioEffectChain *effects;  /* owned */
	LrgLowPass          *low_pass; /* owned */
	LrgReverb           *reverb;   /* owned */

	LfReverbZone         zone;
	LrgReverbPreset      preset;
	gboolean             fog_on;
	LfDungeonFog         fog;
	gchar               *fog_seed; /* the dungeon the fog is for */
};

G_DEFINE_FINAL_TYPE(LfBetterAmbience, lf_better_ambience, G_TYPE_OBJECT)

G_DEFINE_ENUM_TYPE(LfReverbLevel, lf_reverb_level,
	G_DEFINE_ENUM_VALUE(LF_REVERB_LEVEL_OFF, "off"),
	G_DEFINE_ENUM_VALUE(LF_REVERB_LEVEL_LOW, "low"),
	G_DEFINE_ENUM_VALUE(LF_REVERB_LEVEL_MEDIUM, "medium"),
	G_DEFINE_ENUM_VALUE(LF_REVERB_LEVEL_HIGH, "high"))

G_DEFINE_ENUM_TYPE(LfReverbZone, lf_reverb_zone,
	G_DEFINE_ENUM_VALUE(LF_REVERB_ZONE_NONE, "none"),
	G_DEFINE_ENUM_VALUE(LF_REVERB_ZONE_ROOM, "room"),
	G_DEFINE_ENUM_VALUE(LF_REVERB_ZONE_HALL, "hall"),
	G_DEFINE_ENUM_VALUE(LF_REVERB_ZONE_DUNGEON, "dungeon"),
	G_DEFINE_ENUM_VALUE(LF_REVERB_ZONE_CAVE, "cave"),
	G_DEFINE_ENUM_VALUE(LF_REVERB_ZONE_UNDERWATER, "underwater"))

/* ---------------------------------------------------------------- */
/* the laws                                                           */
/* ---------------------------------------------------------------- */

LrgReverbPreset
lf_reverb_zone_get_preset(
	LfReverbZone  zone,
	LfReverbLevel level
){
	if (level == LF_REVERB_LEVEL_OFF)
		return LRG_REVERB_PRESET_OFF;
	switch (zone) {
	case LF_REVERB_ZONE_DUNGEON:
		/* ReverbMod: Low Cave, Medium Stoneroom, High Quarry */
		if (level == LF_REVERB_LEVEL_LOW)
			return LRG_REVERB_PRESET_CAVE;
		return level == LF_REVERB_LEVEL_MEDIUM ? LRG_REVERB_PRESET_STONE_ROOM : LRG_REVERB_PRESET_QUARRY;
	case LF_REVERB_ZONE_CAVE:
		return level == LF_REVERB_LEVEL_HIGH ? LRG_REVERB_PRESET_QUARRY : LRG_REVERB_PRESET_CAVE;
	case LF_REVERB_ZONE_HALL:
		return level == LF_REVERB_LEVEL_LOW ? LRG_REVERB_PRESET_ROOM : LRG_REVERB_PRESET_HALL;
	case LF_REVERB_ZONE_ROOM:
		return level == LF_REVERB_LEVEL_HIGH ? LRG_REVERB_PRESET_STONE_ROOM : LRG_REVERB_PRESET_ROOM;
	case LF_REVERB_ZONE_UNDERWATER:
		return LRG_REVERB_PRESET_UNDERWATER;
	case LF_REVERB_ZONE_NONE:
	default:
		return LRG_REVERB_PRESET_OFF;
	}
}

gboolean
lf_better_ambience_is_underwater(LfSession *session)
{
	LfPlayerMotor *motor;

	g_return_val_if_fail(LF_IS_SESSION(session), FALSE);

	motor = lf_session_get_player_motor(session);
	return motor != NULL && lf_player_motor_get_water_depth(motor) == LF_WATER_DEPTH_SUBMERGED;
}

/* the dungeon's summary, NULL outside a dungeon */
static const LfLocationSummary *
dungeon_summary(LfWorld *world)
{
	LfLocation *location;

	if (world == NULL || lf_world_get_space(world) != LF_SPACE_DUNGEON)
		return NULL;
	location = lf_world_get_location(world);
	return location != NULL ? lf_location_get_summary(location) : NULL;
}

/* DFU IsPlayerInsideDungeonCastle: a castle block of a dungeon */
static gboolean
in_castle(LfSession *session)
{
	return lf_music_get_environment(session) == LF_MUSIC_ENVIRONMENT_CASTLE;
}

LfReverbZone
lf_better_ambience_select_zone(LfSession *session)
{
	const LfLocationSummary *summary;
	LfWorld *world;
	gint building_type;

	g_return_val_if_fail(LF_IS_SESSION(session), LF_REVERB_ZONE_NONE);

	if (lf_better_ambience_is_underwater(session))
		return LF_REVERB_ZONE_UNDERWATER;
	world = lf_session_get_world(session);
	switch (world != NULL ? lf_world_get_space(world) : LF_SPACE_NONE) {
	case LF_SPACE_INTERIOR:
		building_type = -1;
		(void)lf_world_get_interior(world, NULL, &building_type);
		if (building_type == LF_BUILDING_TYPE_TEMPLE || building_type == LF_BUILDING_TYPE_PALACE)
			return LF_REVERB_ZONE_HALL;
		return LF_REVERB_ZONE_ROOM;
	case LF_SPACE_DUNGEON:
		summary = dungeon_summary(world);
		if (in_castle(session))
			return LF_REVERB_ZONE_HALL;
		switch (summary != NULL ? summary->dungeon_type : LF_DUNGEON_TYPE_NO_DUNGEON) {
		case LF_DUNGEON_TYPE_NATURAL_CAVE:
		case LF_DUNGEON_TYPE_MINE:
		case LF_DUNGEON_TYPE_VOLCANIC_CAVES:
		case LF_DUNGEON_TYPE_HARPY_NEST:
		case LF_DUNGEON_TYPE_SPIDER_NEST:
		case LF_DUNGEON_TYPE_SCORPION_NEST:
		case LF_DUNGEON_TYPE_DRAGONS_DEN:
			return LF_REVERB_ZONE_CAVE;
		default:
			return LF_REVERB_ZONE_DUNGEON;
		}
	case LF_SPACE_EXTERIOR:
	case LF_SPACE_NONE:
	default:
		return LF_REVERB_ZONE_NONE;
	}
}

/*
 * lf_better_ambience_compute_fog:
 * The mod draws, in this order: red, green, blue, the start fraction,
 * the distance fraction.
 */
void
lf_better_ambience_compute_fog(
	const gchar  *seed_name,
	gfloat        darkness,
	LfDungeonFog *out
){
	GRand *rand;
	gfloat start;
	guint i;

	g_return_if_fail(seed_name != NULL);
	g_return_if_fail(out != NULL);

	rand = g_rand_new_with_seed(g_str_hash(seed_name));
	for (i = 0; i < 3; i++)
		out->rgb[i] = (gfloat)g_rand_double(rand) * MAX(darkness, 0.0f);
	start = (gfloat)g_rand_double(rand) * (LF_BETTER_AMBIENCE_FOG_MAX_START - LF_BETTER_AMBIENCE_FOG_MIN_START) +
	        LF_BETTER_AMBIENCE_FOG_MIN_START;
	out->start = start;
	out->end = (gfloat)g_rand_double(rand) *
	           (LF_BETTER_AMBIENCE_FOG_MAX_DISTANCE - LF_BETTER_AMBIENCE_FOG_MIN_DISTANCE) +
	           LF_BETTER_AMBIENCE_FOG_MIN_DISTANCE + start;
	g_rand_free(rand);
}

/* ---------------------------------------------------------------- */
/* updating                                                           */
/* ---------------------------------------------------------------- */

/* the fog: on in a dungeon that is no castle, with audio.dungeon-fog */
static void
update_fog(LfBetterAmbience *self)
{
	const LfLocationSummary *summary;
	LfLighting *lighting;
	LfFogSettings settings;
	gboolean wanted;

	g_object_get(self->config, "audio-dungeon-fog", &wanted, NULL);
	summary = dungeon_summary(lf_session_get_world(self->session));
	lighting = lf_session_get_lighting(self->session);
	wanted = wanted && summary != NULL && summary->name != NULL && !in_castle(self->session);

	if (!wanted) {
		if (self->fog_on && lighting != NULL)
			lf_lighting_set_fog_override(lighting, NULL);
		self->fog_on = FALSE;
		g_clear_pointer(&self->fog_seed, g_free);
		return;
	}
	if (!self->fog_on || g_strcmp0(self->fog_seed, summary->name) != 0) {
		lf_better_ambience_compute_fog(summary->name, FOG_DARKNESS, &self->fog);
		g_free(self->fog_seed);
		self->fog_seed = g_strdup(summary->name);
	}
	self->fog_on = TRUE;
	if (lighting == NULL)
		return;
	memset(&settings, 0, sizeof(settings));
	settings.enabled = TRUE;
	settings.type = LRG_FOG_TYPE_LINEAR;
	settings.start = self->fog.start;
	settings.end = self->fog.end;
	settings.sky_color = FALSE;
	memcpy(settings.rgb, self->fog.rgb, sizeof(settings.rgb));
	lf_lighting_set_fog_override(lighting, &settings);
}

void
lf_better_ambience_update(LfBetterAmbience *self)
{
	LfReverbLevel level;
	LrgReverbPreset preset;
	gboolean low_pass;

	g_return_if_fail(LF_IS_BETTER_AMBIENCE(self));

	if (self->session == NULL)
		return;

	/* the zone and its room */
	g_object_get(self->config, "audio-reverb", &level, "audio-low-pass", &low_pass, NULL);
	self->zone = lf_better_ambience_select_zone(self->session);
	preset = lf_reverb_zone_get_preset(self->zone, level);
	if (preset != self->preset) {
		lrg_reverb_set_preset(self->reverb, preset);
		self->preset = preset;
	}
	lrg_audio_effect_set_enabled(LRG_AUDIO_EFFECT(self->reverb), preset != LRG_REVERB_PRESET_OFF);

	/* the head under water muffles everything */
	lrg_low_pass_set_cutoff(self->low_pass,
	                        low_pass && lf_better_ambience_is_underwater(self->session) ?
	                        LF_BETTER_AMBIENCE_UNDERWATER_CUTOFF : LRG_LOW_PASS_OPEN);

	update_fog(self);
}

static gboolean
on_post_update(
	LfHookEvent *event,
	gpointer     user_data
){
	(void)event;
	lf_better_ambience_update(LF_BETTER_AMBIENCE(user_data));
	return FALSE;
}

/* ---------------------------------------------------------------- */
/* GObject                                                            */
/* ---------------------------------------------------------------- */

static void
lf_better_ambience_dispose(GObject *object)
{
	LfBetterAmbience *self;

	self = LF_BETTER_AMBIENCE(object);
	if (self->hooks != NULL) {
		lf_hook_bus_disconnect_owner(self->hooks, self->owner);
		g_clear_object(&self->hooks);
	}
	if (self->session != NULL) {
		if (self->fog_on && lf_session_get_lighting(self->session) != NULL)
			lf_lighting_set_fog_override(lf_session_get_lighting(self->session), NULL);
		g_object_remove_weak_pointer(G_OBJECT(self->session), (gpointer *)&self->session);
		self->session = NULL;
	}
	if (self->effects != NULL)
		lrg_audio_effect_chain_detach_mix(self->effects);
	g_clear_object(&self->effects);
	g_clear_object(&self->low_pass);
	g_clear_object(&self->reverb);
	g_clear_object(&self->config);
	G_OBJECT_CLASS(lf_better_ambience_parent_class)->dispose(object);
}

static void
lf_better_ambience_finalize(GObject *object)
{
	LfBetterAmbience *self;

	self = LF_BETTER_AMBIENCE(object);
	g_free(self->owner);
	g_free(self->fog_seed);
	G_OBJECT_CLASS(lf_better_ambience_parent_class)->finalize(object);
}

static void
lf_better_ambience_class_init(LfBetterAmbienceClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_better_ambience_dispose;
	object_class->finalize = lf_better_ambience_finalize;
}

static void
lf_better_ambience_init(LfBetterAmbience *self)
{
	self->effects = lrg_audio_effect_chain_new();
	self->low_pass = lrg_low_pass_new(LRG_LOW_PASS_OPEN);
	self->reverb = lrg_reverb_new();
	lrg_reverb_set_preset(self->reverb, LRG_REVERB_PRESET_OFF);
	lrg_audio_effect_set_enabled(LRG_AUDIO_EFFECT(self->reverb), FALSE);
	self->preset = LRG_REVERB_PRESET_OFF;
	/* muffle first, then the room: the reverb tail is muffled too */
	lrg_audio_effect_chain_add(self->effects, LRG_AUDIO_EFFECT(self->low_pass));
	lrg_audio_effect_chain_add(self->effects, LRG_AUDIO_EFFECT(self->reverb));
}

LfBetterAmbience *
lf_better_ambience_attach(LfSession *session)
{
	LfBetterAmbience *self;

	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	self = lf_better_ambience_get_for_session(session);
	if (self != NULL)
		return self;

	self = (LfBetterAmbience *)g_object_new(LF_TYPE_BETTER_AMBIENCE, NULL);
	self->session = session;
	g_object_add_weak_pointer(G_OBJECT(session), (gpointer *)&self->session);
	self->config = (LfConfig *)g_object_ref(lf_session_get_config(session));
	g_object_set_data_full(G_OBJECT(session), AMBIENCE_DATA_KEY, self, g_object_unref);
	if (lf_session_get_hooks(session) != NULL) {
		self->hooks = (LfHookBus *)g_object_ref(lf_session_get_hooks(session));
		self->owner = g_strdup_printf("%s:%p", AMBIENCE_HOOK_OWNER, (gpointer)self);
		lf_hook_bus_connect_full(self->hooks, LF_HOOK_POST_UPDATE, self->owner, on_post_update,
		                         self, NULL, 0);
	}
	return self;
}

LfBetterAmbience *
lf_better_ambience_get_for_session(LfSession *session)
{
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	return (LfBetterAmbience *)g_object_get_data(G_OBJECT(session), AMBIENCE_DATA_KEY);
}

LrgAudioEffectChain *
lf_better_ambience_get_effects(LfBetterAmbience *self)
{
	g_return_val_if_fail(LF_IS_BETTER_AMBIENCE(self), NULL);

	return self->effects;
}

LrgReverb *
lf_better_ambience_get_reverb(LfBetterAmbience *self)
{
	g_return_val_if_fail(LF_IS_BETTER_AMBIENCE(self), NULL);

	return self->reverb;
}

LrgLowPass *
lf_better_ambience_get_low_pass(LfBetterAmbience *self)
{
	g_return_val_if_fail(LF_IS_BETTER_AMBIENCE(self), NULL);

	return self->low_pass;
}

gboolean
lf_better_ambience_attach_mix(LfBetterAmbience *self)
{
	g_return_val_if_fail(LF_IS_BETTER_AMBIENCE(self), FALSE);

	return lrg_audio_effect_chain_attach_mix(self->effects, 0);
}

void
lf_better_ambience_detach_mix(LfBetterAmbience *self)
{
	g_return_if_fail(LF_IS_BETTER_AMBIENCE(self));

	lrg_audio_effect_chain_detach_mix(self->effects);
}

LfReverbZone
lf_better_ambience_get_zone(LfBetterAmbience *self)
{
	g_return_val_if_fail(LF_IS_BETTER_AMBIENCE(self), LF_REVERB_ZONE_NONE);

	return self->zone;
}

gboolean
lf_better_ambience_get_dungeon_fog(
	LfBetterAmbience *self,
	LfDungeonFog     *out
){
	g_return_val_if_fail(LF_IS_BETTER_AMBIENCE(self), FALSE);

	if (self->fog_on && out != NULL)
		*out = self->fog;
	return self->fog_on;
}
