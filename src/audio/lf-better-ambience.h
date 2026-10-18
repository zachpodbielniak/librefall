/*
 * lf-better-ambience.h - reverb zones, underwater low-pass, dungeon fog
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M14 (U14.6).  Ports Better Ambience 0.1.4 by Joshua Steinhauer (MIT,
 * Copyright (c) 2020 Josh Steinhauer): ReverbMod (a reverb zone in
 * dungeons, three levels) and FoggyDungeonsMod (a random linear fog per
 * dungeon), extended to every space (rooms, halls, caves, underwater) and
 * with an underwater low-pass, on libregnum's LrgReverb / LrgLowPass on
 * the device mix.  See docs/audio/better-ambience.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_BETTER_AMBIENCE_H
#define LF_BETTER_AMBIENCE_H

#include <glib-object.h>
#include <libregnum.h>

#include "lf-types.h"
#include "lf-enums.h"

G_BEGIN_DECLS

/**
 * LF_BETTER_AMBIENCE_UNDERWATER_CUTOFF:
 *
 * The low-pass cut-off (Hz) with the head under water.
 */
#define LF_BETTER_AMBIENCE_UNDERWATER_CUTOFF (600.0f)

/**
 * LF_BETTER_AMBIENCE_FOG_MIN_START:
 *
 * Better Ambience's "Dungeon Fog" defaults: the fog starts between
 * %LF_BETTER_AMBIENCE_FOG_MIN_START and %LF_BETTER_AMBIENCE_FOG_MAX_START
 * metres from the eye and is complete
 * %LF_BETTER_AMBIENCE_FOG_MIN_DISTANCE ..
 * %LF_BETTER_AMBIENCE_FOG_MAX_DISTANCE metres after its start.
 */
#define LF_BETTER_AMBIENCE_FOG_MIN_START (0.0f)

/**
 * LF_BETTER_AMBIENCE_FOG_MAX_START:
 *
 * See %LF_BETTER_AMBIENCE_FOG_MIN_START.
 */
#define LF_BETTER_AMBIENCE_FOG_MAX_START (10.0f)

/**
 * LF_BETTER_AMBIENCE_FOG_MIN_DISTANCE:
 *
 * See %LF_BETTER_AMBIENCE_FOG_MIN_START.
 */
#define LF_BETTER_AMBIENCE_FOG_MIN_DISTANCE (80.0f)

/**
 * LF_BETTER_AMBIENCE_FOG_MAX_DISTANCE:
 *
 * See %LF_BETTER_AMBIENCE_FOG_MIN_START.
 */
#define LF_BETTER_AMBIENCE_FOG_MAX_DISTANCE (100.0f)

/**
 * LfReverbLevel:
 * @LF_REVERB_LEVEL_OFF: no reverb (classic)
 * @LF_REVERB_LEVEL_LOW: Better Ambience's "Low"
 * @LF_REVERB_LEVEL_MEDIUM: "Medium"
 * @LF_REVERB_LEVEL_HIGH: "High"
 *
 * `audio.reverb`.
 */
typedef enum {
	LF_REVERB_LEVEL_OFF,
	LF_REVERB_LEVEL_LOW,
	LF_REVERB_LEVEL_MEDIUM,
	LF_REVERB_LEVEL_HIGH
} LfReverbLevel;

GType lf_reverb_level_get_type(void) G_GNUC_CONST;
#define LF_TYPE_REVERB_LEVEL (lf_reverb_level_get_type())

/**
 * LfReverbZone:
 * @LF_REVERB_ZONE_NONE: the open air (no reverb)
 * @LF_REVERB_ZONE_ROOM: a building
 * @LF_REVERB_ZONE_HALL: a temple, a palace or a castle's blocks
 * @LF_REVERB_ZONE_DUNGEON: a built dungeon (Better Ambience's zone)
 * @LF_REVERB_ZONE_CAVE: a natural cave, a mine, a nest or a den
 * @LF_REVERB_ZONE_UNDERWATER: the head under water, anywhere
 *
 * The acoustic space the player is in.
 */
typedef enum {
	LF_REVERB_ZONE_NONE,
	LF_REVERB_ZONE_ROOM,
	LF_REVERB_ZONE_HALL,
	LF_REVERB_ZONE_DUNGEON,
	LF_REVERB_ZONE_CAVE,
	LF_REVERB_ZONE_UNDERWATER
} LfReverbZone;

GType lf_reverb_zone_get_type(void) G_GNUC_CONST;
#define LF_TYPE_REVERB_ZONE (lf_reverb_zone_get_type())

/**
 * LfDungeonFog:
 * @rgb: the fog colour (0 .. 1), times the darkness
 * @start: where the fog starts (metres from the eye)
 * @end: where it is complete
 *
 * Better Ambience's random dungeon fog (linear).
 */
typedef struct {
	gfloat rgb[3];
	gfloat start;
	gfloat end;
} LfDungeonFog;

/**
 * lf_reverb_zone_get_preset: (skip)
 * @zone: a zone
 * @level: the configured level
 *
 * The room of a zone: a dungeon is Better Ambience's cave (low), stone
 * room (medium) or quarry (high); a cave a cave (low, medium) or quarry;
 * a hall a room (low) or hall; a room a room (low, medium) or stone
 * room; under water always underwater; the open air and the level off
 * nothing.
 *
 * Returns: the libregnum preset
 */
LrgReverbPreset
lf_reverb_zone_get_preset(
	LfReverbZone  zone,
	LfReverbLevel level
);

/**
 * lf_better_ambience_select_zone:
 * @session: an #LfSession
 *
 * The zone of the player's place now: under water (head submerged)
 * first, then by space: outside none, inside a building a room (temples
 * and palaces a hall), in a dungeon a cave for the cave-like dungeon
 * types (natural cave, mine, volcanic caves, the nests, the dragon's
 * den), a hall in a castle's blocks (DFU IsPlayerInsideDungeonCastle),
 * else a dungeon.
 *
 * Returns: the zone
 */
LfReverbZone
lf_better_ambience_select_zone(LfSession *session);

/**
 * lf_better_ambience_is_underwater:
 * @session: an #LfSession
 *
 * Returns: %TRUE while the player's head is under water
 */
gboolean
lf_better_ambience_is_underwater(LfSession *session);

/**
 * lf_better_ambience_compute_fog:
 * @seed_name: the dungeon's name (the fog's seed)
 * @darkness: Better Ambience's "dungeonDarkness" (1 by default)
 * @out: (out caller-allocates): the fog
 *
 * EnableDungeonFog: a colour of three uniform numbers, a start between
 * the minimum and maximum start, and an end the fog distance after it,
 * all from a generator seeded by the name (the same dungeon always has
 * the same fog; the mod's seed is .NET's string hash, librefall's
 * g_str_hash(), so the colours differ from the mod's).
 */
void
lf_better_ambience_compute_fog(
	const gchar  *seed_name,
	gfloat        darkness,
	LfDungeonFog *out
);

#define LF_TYPE_BETTER_AMBIENCE (lf_better_ambience_get_type())
G_DECLARE_FINAL_TYPE(LfBetterAmbience, lf_better_ambience, LF, BETTER_AMBIENCE, GObject)

/**
 * LfBetterAmbience:
 *
 * The session's Better Ambience (object data, attached by the session):
 * on every post-update it selects the reverb zone and sets the reverb's
 * preset from `audio.reverb`, sets the low-pass's cut-off from
 * `audio.low-pass` and the player's head, and with `audio.dungeon-fog`
 * gives the lighting the dungeon's fog (lf_lighting_set_fog_override()).
 * The reverb and the low-pass sit in an #LrgAudioEffectChain that the
 * game window puts on the device's mix (lf_better_ambience_attach_mix());
 * headless they only hold their parameters.
 */

/**
 * lf_better_ambience_attach:
 * @session: an #LfSession
 *
 * Returns: (transfer none): the session's Better Ambience (created once)
 */
LfBetterAmbience *
lf_better_ambience_attach(LfSession *session);

/**
 * lf_better_ambience_get_for_session:
 * @session: an #LfSession
 *
 * Returns: (transfer none) (nullable): the session's Better Ambience
 */
LfBetterAmbience *
lf_better_ambience_get_for_session(LfSession *session);

/**
 * lf_better_ambience_update:
 * @self: an #LfBetterAmbience
 *
 * Applies the zone, the cut-off and the fog now (the post-update does).
 */
void
lf_better_ambience_update(LfBetterAmbience *self);

/**
 * lf_better_ambience_get_effects: (skip)
 * @self: an #LfBetterAmbience
 *
 * Returns: (transfer none): the low-pass and the reverb, in that order
 */
LrgAudioEffectChain *
lf_better_ambience_get_effects(LfBetterAmbience *self);

/**
 * lf_better_ambience_get_reverb: (skip)
 * @self: an #LfBetterAmbience
 *
 * Returns: (transfer none): the reverb
 */
LrgReverb *
lf_better_ambience_get_reverb(LfBetterAmbience *self);

/**
 * lf_better_ambience_get_low_pass: (skip)
 * @self: an #LfBetterAmbience
 *
 * Returns: (transfer none): the low-pass
 */
LrgLowPass *
lf_better_ambience_get_low_pass(LfBetterAmbience *self);

/**
 * lf_better_ambience_attach_mix:
 * @self: an #LfBetterAmbience
 *
 * Puts the effects on the open audio device's mix.
 *
 * Returns: %TRUE when they process the mix
 */
gboolean
lf_better_ambience_attach_mix(LfBetterAmbience *self);

/**
 * lf_better_ambience_detach_mix:
 * @self: an #LfBetterAmbience
 *
 * Takes the effects off the mix (before the device closes).
 */
void
lf_better_ambience_detach_mix(LfBetterAmbience *self);

/**
 * lf_better_ambience_get_zone:
 * @self: an #LfBetterAmbience
 *
 * Returns: the zone of the last update
 */
LfReverbZone
lf_better_ambience_get_zone(LfBetterAmbience *self);

/**
 * lf_better_ambience_get_dungeon_fog:
 * @self: an #LfBetterAmbience
 * @out: (out caller-allocates) (optional): the fog given to the lighting
 *
 * Returns: %TRUE while the dungeon fog is on
 */
gboolean
lf_better_ambience_get_dungeon_fog(
	LfBetterAmbience *self,
	LfDungeonFog     *out
);

G_END_DECLS

#endif /* LF_BETTER_AMBIENCE_H */
