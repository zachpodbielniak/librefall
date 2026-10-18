/*
 * lf-sound-beds.h - layered ambient loops per environment
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M14 (U14.6).  Two libregnum LrgSoundBed: "outdoor" (the wind bed,
 * whose level follows the wind's strength, and the rain, both
 * low-passed while heard from indoors) and "local" (birds and crickets
 * in the wild, the crowd in town, drips and a deep moan in dungeons).
 * The layers are data/tables/sound-beds.yaml.  See
 * docs/audio/sound-beds.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_SOUND_BEDS_H
#define LF_SOUND_BEDS_H

#include <glib-object.h>
#include <libregnum.h>

#include "lf-types.h"
#include "audio/lf-sound-library.h"
#include "world/lf-weather.h"

G_BEGIN_DECLS

/**
 * LfSoundBedGroup:
 * @LF_SOUND_BED_GROUP_WIND: the wind bed (outdoor)
 * @LF_SOUND_BED_GROUP_RAIN: rain (outdoor)
 * @LF_SOUND_BED_GROUP_FOREST_DAY: birds in the wild by day
 * @LF_SOUND_BED_GROUP_FOREST_NIGHT: crickets at night out of winter
 * @LF_SOUND_BED_GROUP_TOWN: the crowd of a town by day
 * @LF_SOUND_BED_GROUP_DUNGEON_DRIPS: drips under ground
 * @LF_SOUND_BED_GROUP_DUNGEON_WIND: a deep moan under ground
 *
 * The groups the environment sets levels for; the nicks are the
 * `group` values of `data/tables/sound-beds.yaml`.
 */
typedef enum {
	LF_SOUND_BED_GROUP_WIND,
	LF_SOUND_BED_GROUP_RAIN,
	LF_SOUND_BED_GROUP_FOREST_DAY,
	LF_SOUND_BED_GROUP_FOREST_NIGHT,
	LF_SOUND_BED_GROUP_TOWN,
	LF_SOUND_BED_GROUP_DUNGEON_DRIPS,
	LF_SOUND_BED_GROUP_DUNGEON_WIND
} LfSoundBedGroup;

GType lf_sound_bed_group_get_type(void) G_GNUC_CONST;
#define LF_TYPE_SOUND_BED_GROUP (lf_sound_bed_group_get_type())

/**
 * LF_SOUND_BED_GROUP_COUNT:
 *
 * The number of #LfSoundBedGroup values.
 */
#define LF_SOUND_BED_GROUP_COUNT (7)

/**
 * LfSoundBedLevels:
 * @group: the level of each #LfSoundBedGroup, 0 .. 1
 * @muffled: the outdoor bed is heard through walls (low-passed)
 * @wind: the wind's strength the levels were computed with
 *
 * What the beds should play for a place.
 */
typedef struct {
	gfloat   group[LF_SOUND_BED_GROUP_COUNT];
	gboolean muffled;
	gfloat   wind;
} LfSoundBedLevels;

/**
 * lf_sound_beds_wind_for_weather:
 * @tables: (nullable): the tables (`sound-beds`)
 * @weather: a weather
 *
 * Returns: the wind strength of a weather while no daily wind is given,
 *   0 .. 1 (0.2 without the table)
 */
gfloat
lf_sound_beds_wind_for_weather(
	LfTables      *tables,
	LfWeatherType  weather
);

/**
 * lf_sound_beds_compute_levels:
 * @session: an #LfSession
 * @wind: the wind's strength 0 .. 1, or < 0 for the weather's
 * @out: (out caller-allocates): the levels
 *
 * The environment law: outside the wind bed at the wind's strength, the
 * rain at the weather's loudness, by day the crowd in a town (inside a
 * location's rectangle) or the birds in the wild (not in winter, not in
 * rain), crickets at night out of winter and rain; inside a building
 * the wind and the rain muffled (low-passed, at the table's muffled
 * gain); in a dungeon the drips and the moan, and nothing from outside.
 */
void
lf_sound_beds_compute_levels(
	LfSession        *session,
	gfloat            wind,
	LfSoundBedLevels *out
);

#define LF_TYPE_SOUND_BEDS (lf_sound_beds_get_type())
G_DECLARE_FINAL_TYPE(LfSoundBeds, lf_sound_beds, LF, SOUND_BEDS, GObject)

/**
 * LfSoundBeds:
 *
 * The session's sound beds (object data, attached by the session).  On
 * every post-update, with `audio.sound-beds`, the levels of the place
 * fade the layers in and out (off: everything fades out) and the beds'
 * streams are fed; the game window starts the streams on its audio
 * device (lf_sound_beds_start()).  The clips come from the
 * #LfSoundLibrary given with lf_sound_beds_set_library().
 */

/**
 * lf_sound_beds_attach:
 * @session: an #LfSession
 *
 * Returns: (transfer none): the session's beds (created once)
 */
LfSoundBeds *
lf_sound_beds_attach(LfSession *session);

/**
 * lf_sound_beds_get_for_session:
 * @session: an #LfSession
 *
 * Returns: (transfer none) (nullable): the session's beds
 */
LfSoundBeds *
lf_sound_beds_get_for_session(LfSession *session);

/**
 * lf_sound_beds_set_library:
 * @self: an #LfSoundBeds
 * @library: (nullable): where the layers' clips come from
 *
 * (Re)loads every layer of the table whose clip the library has (a
 * pack's replacement file first); layers without one stay silent.
 */
void
lf_sound_beds_set_library(
	LfSoundBeds    *self,
	LfSoundLibrary *library
);

/**
 * lf_sound_beds_set_wind_strength:
 * @self: an #LfSoundBeds
 * @strength: the wind 0 .. 1, or < 0 to follow the weather
 *
 * The input of the wind bed: the sky's daily wind (U14.2) sets it, the
 * weather's own wind is used until then.
 */
void
lf_sound_beds_set_wind_strength(
	LfSoundBeds *self,
	gfloat       strength
);

/**
 * lf_sound_beds_get_wind_strength:
 * @self: an #LfSoundBeds
 *
 * Returns: the strength set, < 0 while the weather's is used
 */
gfloat
lf_sound_beds_get_wind_strength(LfSoundBeds *self);

/**
 * lf_sound_beds_update:
 * @self: an #LfSoundBeds
 *
 * Applies the levels of the place now and feeds the streams (the
 * post-update does).
 */
void
lf_sound_beds_update(LfSoundBeds *self);

/**
 * lf_sound_beds_get_levels:
 * @self: an #LfSoundBeds
 * @out: (out caller-allocates): the levels of the last update
 */
void
lf_sound_beds_get_levels(
	LfSoundBeds      *self,
	LfSoundBedLevels *out
);

/**
 * lf_sound_beds_get_outdoor: (skip)
 * @self: an #LfSoundBeds
 *
 * Returns: (transfer none): the wind and rain bed
 */
LrgSoundBed *
lf_sound_beds_get_outdoor(LfSoundBeds *self);

/**
 * lf_sound_beds_get_local: (skip)
 * @self: an #LfSoundBeds
 *
 * Returns: (transfer none): the place's bed
 */
LrgSoundBed *
lf_sound_beds_get_local(LfSoundBeds *self);

/**
 * lf_sound_beds_get_layer_count:
 * @self: an #LfSoundBeds
 *
 * Returns: the layers loaded into the two beds
 */
guint
lf_sound_beds_get_layer_count(LfSoundBeds *self);

/**
 * lf_sound_beds_start:
 * @self: an #LfSoundBeds
 * @error: return location for a #GError
 *
 * Starts both beds' streams on the open audio device.
 *
 * Returns: %TRUE when they stream
 */
gboolean
lf_sound_beds_start(
	LfSoundBeds  *self,
	GError      **error
);

/**
 * lf_sound_beds_stop:
 * @self: an #LfSoundBeds
 *
 * Stops the streams (before the device closes).
 */
void
lf_sound_beds_stop(LfSoundBeds *self);

G_END_DECLS

#endif /* LF_SOUND_BEDS_H */
