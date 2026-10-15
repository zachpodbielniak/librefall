/*
 * lf-world-time.h - the Daggerfall calendar and clock
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_WORLD_TIME_H
#define LF_WORLD_TIME_H

#include <glib-object.h>
#include "lf-types.h"
#include "world/lf-climate.h"

G_BEGIN_DECLS

/**
 * LF_WORLD_TIME_SECONDS_PER_MINUTE:
 *
 * Seconds in a minute.
 */
#define LF_WORLD_TIME_SECONDS_PER_MINUTE (60)

/**
 * LF_WORLD_TIME_MINUTES_PER_HOUR:
 *
 * Minutes in an hour.
 */
#define LF_WORLD_TIME_MINUTES_PER_HOUR (60)

/**
 * LF_WORLD_TIME_HOURS_PER_DAY:
 *
 * Hours in a day.
 */
#define LF_WORLD_TIME_HOURS_PER_DAY (24)

/**
 * LF_WORLD_TIME_DAYS_PER_WEEK:
 *
 * Days in a week (weeks restart with every month).
 */
#define LF_WORLD_TIME_DAYS_PER_WEEK (7)

/**
 * LF_WORLD_TIME_DAYS_PER_MONTH:
 *
 * Days in every month.
 */
#define LF_WORLD_TIME_DAYS_PER_MONTH (30)

/**
 * LF_WORLD_TIME_MONTHS_PER_YEAR:
 *
 * Months in a year.
 */
#define LF_WORLD_TIME_MONTHS_PER_YEAR (12)

/**
 * LF_WORLD_TIME_SECONDS_PER_DAY:
 *
 * Seconds in a day.
 */
#define LF_WORLD_TIME_SECONDS_PER_DAY (86400)

/**
 * LF_WORLD_TIME_DAWN_HOUR:
 *
 * First hour of the day (sunrise).
 */
#define LF_WORLD_TIME_DAWN_HOUR (6)

/**
 * LF_WORLD_TIME_DUSK_HOUR:
 *
 * First hour of the night (sunset).
 */
#define LF_WORLD_TIME_DUSK_HOUR (18)

/**
 * LF_WORLD_TIME_LIGHTS_OFF_HOUR:
 *
 * Hour city lights switch off.
 */
#define LF_WORLD_TIME_LIGHTS_OFF_HOUR (8)

/**
 * LF_WORLD_TIME_LIGHTS_ON_HOUR:
 *
 * Hour city lights switch on.
 */
#define LF_WORLD_TIME_LIGHTS_ON_HOUR (17)

/**
 * LF_WORLD_TIME_MIDDAY_HOUR:
 *
 * Midday.
 */
#define LF_WORLD_TIME_MIDDAY_HOUR (12)

/**
 * LF_WORLD_TIME_MIDNIGHT_HOUR:
 *
 * Midnight.
 */
#define LF_WORLD_TIME_MIDNIGHT_HOUR (0)

/**
 * LF_WORLD_TIME_CLASSIC_EPOCH:
 *
 * Seconds from year 0 to classic Daggerfall's time zero.
 */
#define LF_WORLD_TIME_CLASSIC_EPOCH (G_GUINT64_CONSTANT(12566016000))

/**
 * LF_WORLD_TIME_CLASSIC_START:
 *
 * Classic minutes of the new game start, 13:30 on the 4th of Morning
 * Star 3E 405.
 */
#define LF_WORLD_TIME_CLASSIC_START (523530u)

/**
 * LF_WORLD_TIME_DEFAULT_SCALE:
 *
 * Game seconds per real second (WorldTime.TimeScale; also the
 * world.time-scale default).
 */
#define LF_WORLD_TIME_DEFAULT_SCALE (12.0)

/**
 * LfWorldSeason:
 * @LF_WORLD_SEASON_FALL: Hearthfire, Frostfall, Sun's Dusk
 * @LF_WORLD_SEASON_SPRING: First Seed, Rain's Hand, Second Seed
 * @LF_WORLD_SEASON_SUMMER: Midyear, Sun's Height, Last Seed
 * @LF_WORLD_SEASON_WINTER: Evening Star, Morning Star, Sun's Dawn
 *
 * Seasons in the game's order, which is also the order of the sky sets
 * after each climate's sky base.
 */
typedef enum {
	LF_WORLD_SEASON_FALL,
	LF_WORLD_SEASON_SPRING,
	LF_WORLD_SEASON_SUMMER,
	LF_WORLD_SEASON_WINTER
} LfWorldSeason;

GType lf_world_season_get_type(void) G_GNUC_CONST;
#define LF_TYPE_WORLD_SEASON (lf_world_season_get_type())

/**
 * LfWorldWeekday:
 * @LF_WORLD_WEEKDAY_SUNDAS: Sundas
 * @LF_WORLD_WEEKDAY_MORNDAS: Morndas
 * @LF_WORLD_WEEKDAY_TIRDAS: Tirdas
 * @LF_WORLD_WEEKDAY_MIDDAS: Middas
 * @LF_WORLD_WEEKDAY_TURDAS: Turdas
 * @LF_WORLD_WEEKDAY_FREDAS: Fredas
 * @LF_WORLD_WEEKDAY_LOREDAS: Loredas
 *
 * Days of the week; every month starts on Sundas.
 */
typedef enum {
	LF_WORLD_WEEKDAY_SUNDAS,
	LF_WORLD_WEEKDAY_MORNDAS,
	LF_WORLD_WEEKDAY_TIRDAS,
	LF_WORLD_WEEKDAY_MIDDAS,
	LF_WORLD_WEEKDAY_TURDAS,
	LF_WORLD_WEEKDAY_FREDAS,
	LF_WORLD_WEEKDAY_LOREDAS
} LfWorldWeekday;

GType lf_world_weekday_get_type(void) G_GNUC_CONST;
#define LF_TYPE_WORLD_WEEKDAY (lf_world_weekday_get_type())

/**
 * LfWorldMonth:
 * @LF_WORLD_MONTH_MORNING_STAR: Morning Star
 * @LF_WORLD_MONTH_SUNS_DAWN: Sun's Dawn
 * @LF_WORLD_MONTH_FIRST_SEED: First Seed
 * @LF_WORLD_MONTH_RAINS_HAND: Rain's Hand
 * @LF_WORLD_MONTH_SECOND_SEED: Second Seed
 * @LF_WORLD_MONTH_MIDYEAR: Midyear
 * @LF_WORLD_MONTH_SUNS_HEIGHT: Sun's Height
 * @LF_WORLD_MONTH_LAST_SEED: Last Seed
 * @LF_WORLD_MONTH_HEARTHFIRE: Hearthfire
 * @LF_WORLD_MONTH_FROSTFALL: Frostfall
 * @LF_WORLD_MONTH_SUNS_DUSK: Sun's Dusk
 * @LF_WORLD_MONTH_EVENING_STAR: Evening Star
 *
 * Months of the year.
 */
typedef enum {
	LF_WORLD_MONTH_MORNING_STAR,
	LF_WORLD_MONTH_SUNS_DAWN,
	LF_WORLD_MONTH_FIRST_SEED,
	LF_WORLD_MONTH_RAINS_HAND,
	LF_WORLD_MONTH_SECOND_SEED,
	LF_WORLD_MONTH_MIDYEAR,
	LF_WORLD_MONTH_SUNS_HEIGHT,
	LF_WORLD_MONTH_LAST_SEED,
	LF_WORLD_MONTH_HEARTHFIRE,
	LF_WORLD_MONTH_FROSTFALL,
	LF_WORLD_MONTH_SUNS_DUSK,
	LF_WORLD_MONTH_EVENING_STAR
} LfWorldMonth;

GType lf_world_month_get_type(void) G_GNUC_CONST;
#define LF_TYPE_WORLD_MONTH (lf_world_month_get_type())

/**
 * LfLunarPhase:
 * @LF_LUNAR_PHASE_NONE: undefined (negative years)
 * @LF_LUNAR_PHASE_NEW: new moon
 * @LF_LUNAR_PHASE_ONE_WAX: one quarter waxing
 * @LF_LUNAR_PHASE_HALF_WAX: half waxing
 * @LF_LUNAR_PHASE_THREE_WAX: three quarters waxing
 * @LF_LUNAR_PHASE_FULL: full moon
 * @LF_LUNAR_PHASE_THREE_WANE: three quarters waning
 * @LF_LUNAR_PHASE_HALF_WANE: half waning
 * @LF_LUNAR_PHASE_ONE_WANE: one quarter waning
 *
 * Moon phases of Masser and Secunda (DaggerfallUnity LunarPhases).
 */
typedef enum {
	LF_LUNAR_PHASE_NONE = -1,
	LF_LUNAR_PHASE_NEW = 0,
	LF_LUNAR_PHASE_ONE_WAX = 1,
	LF_LUNAR_PHASE_HALF_WAX = 2,
	LF_LUNAR_PHASE_THREE_WAX = 3,
	LF_LUNAR_PHASE_FULL = 4,
	LF_LUNAR_PHASE_THREE_WANE = 5,
	LF_LUNAR_PHASE_HALF_WANE = 6,
	LF_LUNAR_PHASE_ONE_WANE = 7
} LfLunarPhase;

GType lf_lunar_phase_get_type(void) G_GNUC_CONST;
#define LF_TYPE_LUNAR_PHASE (lf_lunar_phase_get_type())

/**
 * LfWorldTimeChange:
 * @LF_WORLD_TIME_CHANGE_NONE: nothing changed
 * @LF_WORLD_TIME_CHANGE_HOUR: the hour differs (emit %LF_HOOK_TIME_OF_DAY)
 * @LF_WORLD_TIME_CHANGE_DAY: the day of the month differs
 * @LF_WORLD_TIME_CHANGE_MONTH: the month differs
 * @LF_WORLD_TIME_CHANGE_YEAR: the year differs
 * @LF_WORLD_TIME_CHANGE_DAWN: the hour became the dawn hour
 * @LF_WORLD_TIME_CHANGE_DUSK: the hour became the dusk hour
 * @LF_WORLD_TIME_CHANGE_MIDDAY: the hour became midday
 * @LF_WORLD_TIME_CHANGE_MIDNIGHT: the hour became midnight
 * @LF_WORLD_TIME_CHANGE_LIGHTS_ON: the hour became the lights-on hour
 * @LF_WORLD_TIME_CHANGE_LIGHTS_OFF: the hour became the lights-off hour
 *
 * Milestones lf_world_time_poll_changes() reports, as WorldTime's
 * events.
 */
typedef enum {
	LF_WORLD_TIME_CHANGE_NONE = 0,
	LF_WORLD_TIME_CHANGE_HOUR = 1 << 0,
	LF_WORLD_TIME_CHANGE_DAY = 1 << 1,
	LF_WORLD_TIME_CHANGE_MONTH = 1 << 2,
	LF_WORLD_TIME_CHANGE_YEAR = 1 << 3,
	LF_WORLD_TIME_CHANGE_DAWN = 1 << 4,
	LF_WORLD_TIME_CHANGE_DUSK = 1 << 5,
	LF_WORLD_TIME_CHANGE_MIDDAY = 1 << 6,
	LF_WORLD_TIME_CHANGE_MIDNIGHT = 1 << 7,
	LF_WORLD_TIME_CHANGE_LIGHTS_ON = 1 << 8,
	LF_WORLD_TIME_CHANGE_LIGHTS_OFF = 1 << 9
} LfWorldTimeChange;

GType lf_world_time_change_get_type(void) G_GNUC_CONST;
#define LF_TYPE_WORLD_TIME_CHANGE (lf_world_time_change_get_type())

#define LF_TYPE_WORLD_TIME (lf_world_time_get_type())

G_DECLARE_FINAL_TYPE(LfWorldTime, lf_world_time, LF, WORLD_TIME, GObject)

/**
 * LfWorldTime:
 *
 * The world clock: Daggerfall Unity's DaggerfallDateTime (a calendar
 * of twelve 30-day months, zero-based month and day fields) driven by
 * WorldTime (real seconds times #LfWorldTime:time-scale), plus the sun
 * and sky values SunlightManager and DaggerfallSky derive from it.
 *
 * It emits nothing: the game polls lf_world_time_poll_changes() after
 * each update and emits %LF_HOOK_TIME_OF_DAY itself when the hour
 * changed.  Seconds are kept in double precision (DFU uses float).
 */

/**
 * lf_world_time_new:
 *
 * Returns: (transfer full): a clock at DaggerfallDateTime's default,
 *   12:00:00 on the 1st of Midyear 3E 405, time scale
 *   %LF_WORLD_TIME_DEFAULT_SCALE
 */
LfWorldTime *
lf_world_time_new(void);

/**
 * lf_world_time_new_from_config:
 * @config: a configuration
 *
 * As lf_world_time_new() with #LfWorldTime:time-scale bound to the
 * config's world.time-scale (`world-time-scale`), so later changes
 * follow.
 *
 * Returns: (transfer full): the clock
 */
LfWorldTime *
lf_world_time_new_from_config(LfConfig *config);

/**
 * lf_world_time_get_time_scale:
 * @self: an #LfWorldTime
 *
 * Returns: game seconds per real second
 */
gdouble
lf_world_time_get_time_scale(LfWorldTime *self);

/**
 * lf_world_time_set_time_scale:
 * @self: an #LfWorldTime
 * @scale: game seconds per real second, 0-1000 (clamped)
 */
void
lf_world_time_set_time_scale(
	LfWorldTime *self,
	gdouble      scale
);

/**
 * lf_world_time_set:
 * @self: an #LfWorldTime
 * @year: year of the 3rd era
 * @month: month, 0-11
 * @day: day of the month, 0-29
 * @hour: hour, 0-23
 * @minute: minute, 0-59
 * @second: second, 0 to below 60
 *
 * Sets the date; values past their range carry into the next unit as
 * RaiseTime(0) does.  Change tracking restarts from this date.
 */
void
lf_world_time_set(
	LfWorldTime *self,
	gint         year,
	gint         month,
	gint         day,
	gint         hour,
	gint         minute,
	gdouble      second
);

/**
 * lf_world_time_get_year:
 * @self: an #LfWorldTime
 *
 * Returns: the year
 */
gint
lf_world_time_get_year(LfWorldTime *self);

/**
 * lf_world_time_get_month:
 * @self: an #LfWorldTime
 *
 * Returns: the month, 0-11
 */
gint
lf_world_time_get_month(LfWorldTime *self);

/**
 * lf_world_time_get_day:
 * @self: an #LfWorldTime
 *
 * Returns: the day of the month, 0-29
 */
gint
lf_world_time_get_day(LfWorldTime *self);

/**
 * lf_world_time_get_hour:
 * @self: an #LfWorldTime
 *
 * Returns: the hour, 0-23
 */
gint
lf_world_time_get_hour(LfWorldTime *self);

/**
 * lf_world_time_get_minute:
 * @self: an #LfWorldTime
 *
 * Returns: the minute, 0-59
 */
gint
lf_world_time_get_minute(LfWorldTime *self);

/**
 * lf_world_time_get_second:
 * @self: an #LfWorldTime
 *
 * Returns: the second including its fraction
 */
gdouble
lf_world_time_get_second(LfWorldTime *self);

/**
 * lf_world_time_raise_time:
 * @self: an #LfWorldTime
 * @seconds: game seconds to add, not negative
 *
 * DaggerfallDateTime.RaiseTime: adds the seconds and carries whole
 * minutes, hours, days, months and years upward.
 */
void
lf_world_time_raise_time(
	LfWorldTime *self,
	gdouble      seconds
);

/**
 * lf_world_time_update:
 * @self: an #LfWorldTime
 * @real_seconds: real time elapsed, not negative
 *
 * WorldTime.Update: raises time by @real_seconds times the time scale.
 */
void
lf_world_time_update(
	LfWorldTime *self,
	gdouble      real_seconds
);

/**
 * lf_world_time_poll_changes:
 * @self: an #LfWorldTime
 *
 * WorldTime.RaiseEvents: compares the date with the one seen at the
 * previous poll (or the last lf_world_time_set()) and remembers the
 * current one.  Several hours passing between polls still report one
 * hour change, like Daggerfall Unity.
 *
 * Returns: the #LfWorldTimeChange flags that apply
 */
LfWorldTimeChange
lf_world_time_poll_changes(LfWorldTime *self);

/**
 * lf_world_time_to_seconds:
 * @self: an #LfWorldTime
 *
 * Returns: whole seconds since year 0
 */
guint64
lf_world_time_to_seconds(LfWorldTime *self);

/**
 * lf_world_time_from_seconds:
 * @self: an #LfWorldTime
 * @seconds: seconds since year 0
 *
 * DaggerfallDateTime.FromSeconds; change tracking restarts.
 */
void
lf_world_time_from_seconds(
	LfWorldTime *self,
	guint64      seconds
);

/**
 * lf_world_time_to_classic:
 * @self: an #LfWorldTime
 *
 * Returns: minutes since the classic epoch, as stored in classic saves
 */
guint32
lf_world_time_to_classic(LfWorldTime *self);

/**
 * lf_world_time_from_classic:
 * @self: an #LfWorldTime
 * @minutes: minutes since the classic epoch
 */
void
lf_world_time_from_classic(
	LfWorldTime *self,
	guint32      minutes
);

/**
 * lf_world_time_set_classic_start:
 * @self: an #LfWorldTime
 *
 * The classic new game time, 13:30 on the 4th of Morning Star 3E 405.
 */
void
lf_world_time_set_classic_start(LfWorldTime *self);

/**
 * lf_world_time_get_minute_of_day:
 * @self: an #LfWorldTime
 *
 * Returns: hour * 60 + minute, 0-1439
 */
gint
lf_world_time_get_minute_of_day(LfWorldTime *self);

/**
 * lf_world_time_get_day_of_month:
 * @self: an #LfWorldTime
 *
 * Returns: the day of the month, 1-30
 */
gint
lf_world_time_get_day_of_month(LfWorldTime *self);

/**
 * lf_world_time_get_day_of_year:
 * @self: an #LfWorldTime
 *
 * Returns: the day of the year, 1-360
 */
gint
lf_world_time_get_day_of_year(LfWorldTime *self);

/**
 * lf_world_time_get_weekday:
 * @self: an #LfWorldTime
 *
 * Returns: the day of the week (day of the month modulo 7)
 */
LfWorldWeekday
lf_world_time_get_weekday(LfWorldTime *self);

/**
 * lf_world_time_get_month_value:
 * @self: an #LfWorldTime
 *
 * Returns: the month
 */
LfWorldMonth
lf_world_time_get_month_value(LfWorldTime *self);

/**
 * lf_world_time_get_season:
 * @self: an #LfWorldTime
 *
 * DaggerfallDateTime.SeasonValue with clean month boundaries: winter
 * is months 11, 0, 1; spring 2-4; summer 5-7; fall 8-10.
 *
 * Returns: the season
 */
LfWorldSeason
lf_world_time_get_season(LfWorldTime *self);

/**
 * lf_world_time_get_climate_season:
 * @self: an #LfWorldTime
 *
 * Returns: %LF_CLIMATE_SEASON_WINTER in winter, otherwise
 *   %LF_CLIMATE_SEASON_SUMMER (rain variants follow the weather)
 */
LfClimateSeason
lf_world_time_get_climate_season(LfWorldTime *self);

/**
 * lf_world_time_is_day:
 * @self: an #LfWorldTime
 *
 * Returns: %TRUE from 06:00 to before 18:00
 */
gboolean
lf_world_time_is_day(LfWorldTime *self);

/**
 * lf_world_time_is_night:
 * @self: an #LfWorldTime
 *
 * Returns: %TRUE before 06:00 and from 18:00
 */
gboolean
lf_world_time_is_night(LfWorldTime *self);

/**
 * lf_world_time_is_city_lights_on:
 * @self: an #LfWorldTime
 *
 * Returns: %TRUE from 17:00 to before 08:00
 */
gboolean
lf_world_time_is_city_lights_on(LfWorldTime *self);

/**
 * lf_world_time_get_lunar_phase:
 * @self: an #LfWorldTime
 * @masser: %TRUE for Masser, %FALSE for Secunda
 *
 * DaggerfallDateTime.GetLunarPhase: (day of year + year * 360 +
 * offset) % 32 with offset 3 for Masser and -1 for Secunda.
 *
 * Returns: the phase
 */
LfLunarPhase
lf_world_time_get_lunar_phase(
	LfWorldTime *self,
	gboolean     masser
);

/**
 * lf_world_time_get_day_fraction:
 * @self: an #LfWorldTime
 *
 * (minute of day - 360) / 720: 0 at dawn, 0.5 at midday, 1 at dusk,
 * outside 0-1 at night (SunlightManager / DaggerfallSky "time").
 *
 * Returns: the fraction
 */
gfloat
lf_world_time_get_day_fraction(LfWorldTime *self);

/**
 * lf_world_time_get_sun_pitch:
 * @self: an #LfWorldTime
 *
 * Returns: 180 * the day fraction, the X rotation in degrees
 *   SunlightManager gives the sun (0 rising in the east, 90 overhead)
 */
gfloat
lf_world_time_get_sun_pitch(LfWorldTime *self);

/**
 * lf_world_time_get_sun_direction:
 * @self: an #LfWorldTime
 * @out_direction: (out caller-allocates) (array fixed-size=3): the
 *   engine-space unit direction sunlight travels (from the sun)
 *
 * The forward axis of Quaternion.Euler(pitch, -90, 0)
 * (SunlightManager.Angle = -90): (-1, 0, 0) at dawn, (0, -1, 0) at
 * midday.
 */
void
lf_world_time_get_sun_direction(
	LfWorldTime *self,
	gfloat      *out_direction
);

/**
 * lf_world_time_get_daylight_scale:
 * @self: an #LfWorldTime
 *
 * SunlightManager.DaylightScale: the game scene's light curve at the
 * day fraction (0 at dawn and dusk, 0.96 at midday); 0 at night when
 * the sun is off.
 *
 * Returns: the sunlight intensity factor
 */
gfloat
lf_world_time_get_daylight_scale(LfWorldTime *self);

/**
 * lf_world_time_get_sky_frame:
 * @self: an #LfWorldTime
 *
 * DaggerfallSky: (int)(sky curve(day fraction) * 64) by day, 0 at
 * night.  Frames from 32 show the afternoon (DFU draws 63 - frame).
 *
 * Returns: the sky animation frame, 0-64
 */
gint
lf_world_time_get_sky_frame(LfWorldTime *self);

/**
 * lf_world_time_get_sky_index:
 * @self: an #LfWorldTime
 * @sky_base: the climate's sky base (#LfClimateSettings.sky_base)
 *
 * Returns: the SKY set for clear weather: sky base + season
 */
gint
lf_world_time_get_sky_index(
	LfWorldTime *self,
	gint         sky_base
);

G_END_DECLS

#endif /* LF_WORLD_TIME_H */
