/*
 * lf-look-luts.h - colour lookup tables over the M8 colour grade: by
 *                  time of day, weather and space, and the player's own
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M14 unit U14.1.  `video.lut-time-of-day` blends built-in tables
 * (dawn, day, dusk, night, rain, snow, fog, dungeon; our own grades,
 * baked by libregnum's LrgColorGrade) by the hour, the weather and the
 * space; `video.lut-dir` replaces any of them with the player's .cube
 * files of the same names; `video.colour-lut` is one more .cube applied
 * after them.  The game draws the result through the M8 grade
 * (lrg_color_grade_set_lut(), `video.lut-strength`).  See
 * docs/look/luts.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_LOOK_LUTS_H
#define LF_LOOK_LUTS_H

#include <glib-object.h>
#include <libregnum.h>

#include "lf-types.h"
#include "lf-enums.h"
#include "config/lf-config.h"
#include "world/lf-weather.h"

G_BEGIN_DECLS

/**
 * LfLookLut:
 * @LF_LOOK_LUT_DAWN: sunrise, warm and soft
 * @LF_LOOK_LUT_DAY: daylight, nearly neutral
 * @LF_LOOK_LUT_DUSK: sunset, golden
 * @LF_LOOK_LUT_NIGHT: night, cool and muted
 * @LF_LOOK_LUT_RAIN: rain and storms, grey and cool
 * @LF_LOOK_LUT_SNOW: snow, cold and bright
 * @LF_LOOK_LUT_FOG: fog, flat
 * @LF_LOOK_LUT_DUNGEON: dungeons, warm torchlight and deep shadows
 * @LF_LOOK_LUT_COUNT: the number of tables
 *
 * The built-in tables of the time-of-day grade; the file of each in
 * `video.lut-dir` is its nick plus ".cube" ("dawn.cube", ...).
 */
typedef enum {
	LF_LOOK_LUT_DAWN,
	LF_LOOK_LUT_DAY,
	LF_LOOK_LUT_DUSK,
	LF_LOOK_LUT_NIGHT,
	LF_LOOK_LUT_RAIN,
	LF_LOOK_LUT_SNOW,
	LF_LOOK_LUT_FOG,
	LF_LOOK_LUT_DUNGEON,
	LF_LOOK_LUT_COUNT
} LfLookLut;

GType lf_look_lut_get_type(void) G_GNUC_CONST;
#define LF_TYPE_LOOK_LUT (lf_look_lut_get_type())

/**
 * LF_LOOK_LUT_SIZE:
 *
 * The side of the built-in tables and of the blends.
 */
#define LF_LOOK_LUT_SIZE (17)

/**
 * lf_look_luts_weights:
 * @hour: the hour of the day, 0 .. 24 (fractions allowed)
 * @weather: the weather outside
 * @space: the player's space
 * @out_weights: (out caller-allocates) (array fixed-size=8): one weight
 *   per #LfLookLut, summing to 1
 *
 * Dungeons use the dungeon table alone; interiors the time of day at
 * half strength toward the day table, no weather.  Outside: night until
 * 5, dawn 5 .. 8, day 8 .. 17, dusk 17 .. 20, night from 20, each
 * crossing over an hour; the weather then takes 0.6 of the weight (rain
 * and thunder: rain, snow: snow, fog: fog, overcast: 0.3 of rain).
 * Pure.
 */
void
lf_look_luts_weights(
	gdouble        hour,
	LfWeatherType  weather,
	LfSpace        space,
	gfloat        *out_weights
);

#define LF_TYPE_LOOK_LUTS (lf_look_luts_get_type())
G_DECLARE_FINAL_TYPE(LfLookLuts, lf_look_luts, LF, LOOK_LUTS, GObject)

/**
 * lf_look_luts_new:
 *
 * The built-in tables, no player files.
 *
 * Returns: (transfer full): a new #LfLookLuts
 */
LfLookLuts *
lf_look_luts_new(void);

/**
 * lf_look_luts_get_builtin: (skip)
 * @which: a table
 *
 * Returns: (transfer full): the built-in table @which (baked from our own
 *   grade), or %NULL for %LF_LOOK_LUT_COUNT
 */
LrgColorLut *
lf_look_luts_get_builtin(LfLookLut which);

/**
 * lf_look_luts_load:
 * @self: an #LfLookLuts
 * @lut_dir: (nullable): `video.lut-dir`: a directory whose dawn.cube ..
 *   dungeon.cube replace the built-in tables (missing files keep them);
 *   %NULL or "" for none
 * @user_lut: (nullable): `video.colour-lut`: a .cube applied after the
 *   time-of-day grade; %NULL or "" for none
 * @error: return location for a #GError
 *
 * Loads the player's tables.  A directory that does not exist, a file
 * that does not parse, or a missing @user_lut is an error: nothing
 * changes then (the tables loaded before stay).
 *
 * Returns: %TRUE on success
 */
gboolean
lf_look_luts_load(
	LfLookLuts   *self,
	const gchar  *lut_dir,
	const gchar  *user_lut,
	GError      **error
);

/**
 * lf_look_luts_get: (skip)
 * @self: an #LfLookLuts
 * @which: a table
 *
 * Returns: (transfer none): the table in use for @which (the player's
 *   file or the built-in one)
 */
LrgColorLut *
lf_look_luts_get(
	LfLookLuts *self,
	LfLookLut   which
);

/**
 * lf_look_luts_get_user: (skip)
 * @self: an #LfLookLuts
 *
 * Returns: (transfer none) (nullable): the `video.colour-lut` table
 */
LrgColorLut *
lf_look_luts_get_user(LfLookLuts *self);

/**
 * lf_look_luts_compose: (skip)
 * @self: an #LfLookLuts
 * @time_of_day: whether to blend the time-of-day tables
 *   (`video.lut-time-of-day`)
 * @hour: the hour, 0 .. 24
 * @weather: the weather outside
 * @space: the player's space
 *
 * The table the 3D view is graded with: the blend of
 * lf_look_luts_weights() (when @time_of_day), followed by the player's
 * table (when loaded).  The result is cached while the hour moves less
 * than five minutes and nothing else changes.
 *
 * Returns: (transfer full) (nullable): the table, %NULL when there is
 *   none (no time of day and no player table)
 */
LrgColorLut *
lf_look_luts_compose(
	LfLookLuts    *self,
	gboolean       time_of_day,
	gdouble        hour,
	LfWeatherType  weather,
	LfSpace        space
);

/**
 * lf_look_luts_get_for_config:
 * @config: the configuration
 *
 * The tables of @config (kept on it), reloaded when `video.lut-dir` or
 * `video.colour-lut` change; a load failure is logged once per value and
 * keeps the tables loaded before.
 *
 * Returns: (transfer none): the tables
 */
LfLookLuts *
lf_look_luts_get_for_config(LfConfig *config);

G_END_DECLS

#endif /* LF_LOOK_LUTS_H */
