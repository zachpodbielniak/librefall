/*
 * lf-sky-view.h - the enhanced sky: bodies, presets, clouds, storms
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M14 U14.2.  The presentation half of the enhanced sky and weather
 * (docs/world/sky.org): the sun disc, Masser and Secunda with their
 * calendar phases and the stars (LrgSkyBodies), the procedural sky by
 * weather preset, the cloud deck and its shadows (LrgCloudLayer,
 * LrgGroundOverlay), storms and rain curtains on the horizon with their
 * lightning and thunder, lying snow and its tracks, the wind in the
 * trees, seasonal nature flats and the rest time-lapse.  Every part is
 * behind its own option (video.sky-*, weather.*); with all of them off
 * (the default) the overworld draws exactly what it did before.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_SKY_VIEW_H
#define LF_SKY_VIEW_H

#include <glib-object.h>
#include <libregnum.h>

#include "lf-types.h"
#include "lf-enums.h"
#include "world/lf-weather.h"
#include "world/lf-world-time.h"
#include "world/lf-overworld.h"

G_BEGIN_DECLS

/**
 * LF_SKY_MOON_PERIOD:
 *
 * Days from one full moon to the next for both moons (Daggerfall
 * Unity's lunar cycle).
 */
#define LF_SKY_MOON_PERIOD (32)

/**
 * LfSkyPreset:
 * @zenith: (array fixed-size=3): the colour overhead, 0-255
 * @horizon: (array fixed-size=3): the colour at the horizon
 * @sun: (array fixed-size=4): the sun disc's colour (alpha 0: hidden by
 *   the weather)
 * @cloud_lit: (array fixed-size=3): the sunlit cloud colour
 * @cloud_shade: (array fixed-size=3): the shaded cloud underside
 * @stars: how much of the star field the weather lets through, 0 .. 1
 *
 * A sky at one time of day under one weather.  Plain value type.
 */
typedef struct {
	guint8 zenith[3];
	guint8 horizon[3];
	guint8 sun[4];
	guint8 cloud_lit[3];
	guint8 cloud_shade[3];
	gfloat stars;
} LfSkyPreset;

#define LF_TYPE_SKY_VIEW (lf_sky_view_get_type())

G_DECLARE_FINAL_TYPE(LfSkyView, lf_sky_view, LF, SKY_VIEW, GObject)

/**
 * LfSkyView:
 *
 * Owned by the game while it has a window; the overworld asks it what
 * to draw (lf_overworld_set_sky_view()).  lf_sky_view_sync() reads the
 * options, the clock, the weather and the #LfAtmosphere once a frame;
 * the draw calls only draw.
 */

/**
 * lf_sky_view_new:
 *
 * Returns: (transfer full): a sky view with every part off
 */
LfSkyView *
lf_sky_view_new(void);

/**
 * lf_sky_view_moon_phase:
 * @clock: the clock
 * @masser: %TRUE for Masser, %FALSE for Secunda
 *
 * The continuous phase of a moon (0 new, 0.5 full) from the Daggerfall
 * calendar, matching lf_world_time_get_lunar_phase(): the day of the
 * cycle (day of year + year x 360 + 3 for Masser, - 1 for Secunda,
 * modulo %LF_SKY_MOON_PERIOD) is full at 0 and new at 16, and the hour
 * moves it smoothly between days.
 *
 * Returns: the phase, 0 .. 1
 */
gdouble
lf_sky_view_moon_phase(
	LfWorldTime *clock,
	gboolean     masser
);

/**
 * lf_sky_view_sun_angle:
 * @hours: the hour of the day, fractional
 *
 * The sun's angle along its arc as LfWorldTime moves it (rising due
 * east at 6, overhead at 12, setting due west at 18).
 *
 * Returns: radians (lrg_celestial_orbit_direction() with tilt 0)
 */
gdouble
lf_sky_view_sun_angle(gdouble hours);

/**
 * lf_sky_view_get_preset:
 * @weather: the weather
 * @sun_height: the y of the unit direction to the sun
 * @out: (out caller-allocates): the preset
 *
 * The procedural sky of a weather at a sun height: night, dawn and dusk
 * glow, then the weather's own day sky (deep blue when sunny, grey when
 * overcast, dark slate in storms, pale in snow); bad weather hides the
 * sun and the stars.
 */
void
lf_sky_view_get_preset(
	LfWeatherType  weather,
	gfloat         sun_height,
	LfSkyPreset   *out
);

/**
 * lf_sky_view_seasonal_tint:
 * @season: the season
 * @record: the nature flat's record (1-31)
 * @out_rgba: (out caller-allocates) (array fixed-size=4): the tint
 *
 * Seasonal nature flats: fresh light greens in spring, the plain art
 * in summer, autumn colours (warmer for the lower records, the trees,
 * than the high ones), and the classic snowy winter archive (no tint).
 *
 * Returns: %TRUE when the flat is tinted (not summer or winter)
 */
gboolean
lf_sky_view_seasonal_tint(
	LfWorldSeason  season,
	guint          record,
	guint8        *out_rgba
);

/**
 * lf_sky_view_sync:
 * @self: an #LfSkyView
 * @session: the session (options, clock, weather, atmosphere, rest)
 * @overworld: (nullable): the drawn overworld (its floating origin)
 * @delta: real seconds since the last frame
 *
 * Once a frame before drawing: the bodies' directions and phases, the
 * preset, the cloud cover and drift, the distant weather, the
 * lightning on the horizon (its thunder plays through the session
 * after its distance at the speed of sound), the wind and the
 * footprints in lying snow.
 */
void
lf_sky_view_sync(
	LfSkyView   *self,
	LfSession   *session,
	LfOverworld *overworld,
	gdouble      delta
);

/**
 * lf_sky_view_is_procedural:
 * @self: an #LfSkyView
 *
 * Returns: %TRUE when `video.sky-procedural` replaces the painted sky
 */
gboolean
lf_sky_view_is_procedural(LfSkyView *self);

/**
 * lf_sky_view_apply_dome: (skip)
 * @self: an #LfSkyView
 * @dome: the overworld's sky dome
 *
 * The procedural sky: the preset's gradient on @dome, the band
 * removed, the dome's own sun hidden (the bodies draw it).
 */
void
lf_sky_view_apply_dome(
	LfSkyView  *self,
	LrgSkyDome *dome
);

/**
 * lf_sky_view_draw_sky:
 * @self: an #LfSkyView
 * @eye: (array fixed-size=3): the camera, draw space
 * @sky_radius: the dome's radius
 *
 * After the sky dome: stars, sun and moons, distant storms and rain
 * curtains with their lightning, then the cloud deck.
 */
void
lf_sky_view_draw_sky(
	LfSkyView    *self,
	const gfloat *eye,
	gfloat        sky_radius
);

/**
 * lf_sky_view_begin_ground: (skip)
 * @self: an #LfSkyView
 * @terrain: the overworld's terrain, already drawn
 *
 * Starts the overlay pass for lying snow, its tracks and the cloud
 * shadows (lrg_ground_overlay_begin()); draw the chunks again, then
 * lf_sky_view_end_ground().
 *
 * Returns: %FALSE when there is nothing to overlay
 */
gboolean
lf_sky_view_begin_ground(
	LfSkyView  *self,
	LrgTerrain *terrain
);

/**
 * lf_sky_view_begin_objects: (skip)
 * @self: an #LfSkyView
 * @terrain: the overworld's terrain (its floating origin places the
 *   clouds and the tracks)
 *
 * Starts the same overlay over the pixel scenes' models, objects and
 * props (lrg_ground_overlay_begin_objects()): roofs take the snow, every
 * surface the cloud shadows.  Draw the scenes with the returned shader
 * (lf_scene_draw_overlay()), then lf_sky_view_end_objects().
 *
 * Returns: (transfer none) (nullable): the shader, %NULL when there is
 *   nothing to overlay
 */
GrlShader *
lf_sky_view_begin_objects(
	LfSkyView  *self,
	LrgTerrain *terrain
);

/**
 * lf_sky_view_set_object_matrix: (skip)
 * @self: an #LfSkyView
 * @matrix: (array fixed-size=16): the matrix the next draw sits under
 *
 * See lrg_ground_overlay_set_model_matrix().
 */
void
lf_sky_view_set_object_matrix(
	LfSkyView    *self,
	const gfloat *matrix
);

/**
 * lf_sky_view_end_objects: (skip)
 * @self: an #LfSkyView
 */
void
lf_sky_view_end_objects(LfSkyView *self);

/**
 * lf_sky_view_end_ground: (skip)
 * @self: an #LfSkyView
 * @terrain: the terrain
 */
void
lf_sky_view_end_ground(
	LfSkyView  *self,
	LrgTerrain *terrain
);

/**
 * lf_sky_view_get_wind:
 * @self: an #LfSkyView
 * @out_x: (out): downwind direction x
 * @out_z: (out): downwind direction z
 * @out_lean: (out): steady bend per metre of height
 * @out_gust: (out): swaying bend per metre of height
 * @out_frequency: (out): sway, radians per second
 * @out_time: (out): the sway clock, seconds
 *
 * The wind the nature flats sway in (calm without `weather.wind`).
 *
 * Returns: %TRUE when there is wind
 */
gboolean
lf_sky_view_get_wind(
	LfSkyView *self,
	gfloat    *out_x,
	gfloat    *out_z,
	gfloat    *out_lean,
	gfloat    *out_gust,
	gfloat    *out_frequency,
	gdouble   *out_time
);

/**
 * lf_sky_view_get_bodies: (skip)
 * @self: an #LfSkyView
 *
 * Returns: (transfer none): the sun, moons and stars
 */
LrgSkyBodies *
lf_sky_view_get_bodies(LfSkyView *self);

/**
 * lf_sky_view_get_clouds: (skip)
 * @self: an #LfSkyView
 *
 * Returns: (transfer none): the cloud deck (its shadows can be projected
 *   by a shadow pass: lrg_cloud_layer_sample_shadow(),
 *   lrg_cloud_layer_bake_shadow_image())
 */
LrgCloudLayer *
lf_sky_view_get_clouds(LfSkyView *self);

/**
 * lf_sky_view_get_preset_now:
 * @self: an #LfSkyView
 * @out: (out caller-allocates): the preset of the last sync
 */
void
lf_sky_view_get_preset_now(
	LfSkyView   *self,
	LfSkyPreset *out
);

/**
 * lf_sky_view_get_display_hours:
 * @self: an #LfSkyView
 *
 * Returns: the hour the sky shows: the clock's, or while resting with
 *   `video.sky-time-lapse` the clock's plus the part of the next hour
 *   the rest has run
 */
gdouble
lf_sky_view_get_display_hours(LfSkyView *self);

/**
 * lf_sky_view_get_sighting_count:
 * @self: an #LfSkyView
 *
 * Returns: the distant showers and storms drawn
 */
guint
lf_sky_view_get_sighting_count(LfSkyView *self);

/**
 * lf_sky_view_strike:
 * @self: an #LfSkyView
 *
 * A lightning strike in the strongest distant storm now (window tests,
 * scripts).
 *
 * Returns: %FALSE when no distant storm is in sight
 */
gboolean
lf_sky_view_strike(LfSkyView *self);

/**
 * lf_sky_view_release_gpu:
 * @self: an #LfSkyView
 *
 * Drops the shaders while the context is alive.
 */
void
lf_sky_view_release_gpu(LfSkyView *self);

G_END_DECLS

#endif /* LF_SKY_VIEW_H */
