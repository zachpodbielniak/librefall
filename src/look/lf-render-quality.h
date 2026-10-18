/*
 * lf-render-quality.h - M14 lighting options: shadows, volumetric air,
 *                       clustered lights, interior lighting rules
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M14 unit U14.1.  What the video.* lighting options mean for
 * libregnum's renderer (LrgShadowRenderer, LrgLightSet's clusters and
 * volumetric air): pure tables and rules, shared by LfLighting (which
 * applies them), the graphics presets and the tests.  Every option
 * defaults to the classic look.  See docs/world/shadows.org and
 * docs/world/lighting.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_RENDER_QUALITY_H
#define LF_RENDER_QUALITY_H

#include <glib-object.h>

#include "lf-types.h"
#include "lf-enums.h"

G_BEGIN_DECLS

/**
 * LfShadowQuality:
 * @LF_SHADOW_QUALITY_OFF: no shadows (classic)
 * @LF_SHADOW_QUALITY_LOW: one sun cascade, no point light shadows
 * @LF_SHADOW_QUALITY_MEDIUM: two sun cascades, the torch's shadow
 * @LF_SHADOW_QUALITY_HIGH: three cascades, two shadowed point lights
 * @LF_SHADOW_QUALITY_ULTRA: four cascades, four shadowed point lights,
 *   a wider filter
 *
 * `video.shadows`.  Nicks: "off", "low", "medium", "high", "ultra".
 */
typedef enum {
	LF_SHADOW_QUALITY_OFF,
	LF_SHADOW_QUALITY_LOW,
	LF_SHADOW_QUALITY_MEDIUM,
	LF_SHADOW_QUALITY_HIGH,
	LF_SHADOW_QUALITY_ULTRA
} LfShadowQuality;

GType lf_shadow_quality_get_type(void) G_GNUC_CONST;
#define LF_TYPE_SHADOW_QUALITY (lf_shadow_quality_get_type())

/**
 * LfInteriorLighting:
 * @LF_INTERIOR_LIGHTING_CLASSIC: classic Daggerfall: the interior's day
 *   or night ambient, its candles always the same
 * @LF_INTERIOR_LIGHTING_DAYLIGHT: daylight through the windows by day
 *   (window lights, a brighter ambient, candles dimmed), the candles
 *   alone at night
 *
 * `video.interior-lighting`.  Nicks: "classic", "daylight".
 */
typedef enum {
	LF_INTERIOR_LIGHTING_CLASSIC,
	LF_INTERIOR_LIGHTING_DAYLIGHT
} LfInteriorLighting;

GType lf_interior_lighting_get_type(void) G_GNUC_CONST;
#define LF_TYPE_INTERIOR_LIGHTING (lf_interior_lighting_get_type())

/**
 * LF_SHADOW_PRIORITY_TORCH:
 *
 * Shadow priority of the player's torch (highest).
 */
#define LF_SHADOW_PRIORITY_TORCH (3)

/**
 * LF_SHADOW_PRIORITY_SPELL:
 *
 * Shadow priority of spell lights (`video.spell-shadows`).
 */
#define LF_SHADOW_PRIORITY_SPELL (2)

/**
 * LF_SHADOW_PRIORITY_KEY:
 *
 * Shadow priority of the space's own lights in dungeons and interiors
 * (the key lights; nearest first).
 */
#define LF_SHADOW_PRIORITY_KEY (1)

/**
 * LfShadowSettings:
 * @sun_resolution: texels of one cascade's side (0: no sun shadow)
 * @cascades: sun cascades
 * @distance: how far the sun's shadow reaches (metres)
 * @point_resolution: texels of a cube face's side
 * @point_lights: shadowed point lights per frame (0: none)
 * @point_distance: reach of point light shadows from the eye (metres)
 * @filter: percentage-closer filter radius in texels
 *
 * What a #LfShadowQuality asks of LrgShadowRenderer.
 */
typedef struct {
	guint  sun_resolution;
	guint  cascades;
	gfloat distance;
	guint  point_resolution;
	guint  point_lights;
	gfloat point_distance;
	guint  filter;
} LfShadowSettings;

/**
 * lf_shadow_settings_for_quality:
 * @quality: `video.shadows`
 * @distance: `video.shadow-distance` (metres)
 * @out: (out caller-allocates): the renderer settings
 *
 * low: one 1024 cascade over half the distance, no point shadows;
 * medium: two 2048 cascades, one 256 cube (the torch); high: three
 * 2048 cascades, two 512 cubes; ultra: four 2048 cascades over 1.5 x
 * the distance, four 512 cubes and a 5 x 5 filter.  Point shadows reach
 * 40 metres.  Pure.
 *
 * Returns: %FALSE (and @out zeroed) for %LF_SHADOW_QUALITY_OFF
 */
gboolean
lf_shadow_settings_for_quality(
	LfShadowQuality   quality,
	gdouble           distance,
	LfShadowSettings *out
);

/**
 * LfAirSettings:
 * @density: scattering per metre
 * @anisotropy: the phase function's g
 * @intensity: multiplier of the scattered light
 * @steps: march steps, 0 for the closed form of a thin haze (no march, no
 *   shafts: outside while the sun is high)
 * @distance: march distance (metres)
 * @tint: (array fixed-size=3): the air's colour, 0 .. 1
 *
 * The volumetric air of a space (lf_air_settings_for()).
 */
typedef struct {
	gfloat density;
	gfloat anisotropy;
	gfloat intensity;
	guint  steps;
	gfloat distance;
	gfloat tint[3];
} LfAirSettings;

/**
 * lf_air_settings_for:
 * @space: the space the player is in
 * @sun_height: the sun's elevation as a sine (-1 below .. 1 overhead)
 * @density_scale: `video.volumetric-density` (0 turns the air off)
 * @out: (out caller-allocates): the air
 *
 * Dungeons: a dusty air (0.03 / m, g 0.35) the torch and the key lights
 * shine through; interiors a lighter one; outside a thin haze that
 * thickens and warms at dawn and dusk (sun low: up to 0.006 / m, g
 * 0.8, so shafts form behind buildings and trees), none at night.
 * Pure.
 *
 * Returns: %FALSE when there is no air (scale 0, no space, an exterior
 *   night)
 */
gboolean
lf_air_settings_for(
	LfSpace        space,
	gfloat         sun_height,
	gdouble        density_scale,
	LfAirSettings *out
);

/**
 * LfInteriorLight:
 * @ambient: (array fixed-size=3): the interior's ambient light
 * @candle_scale: multiplier of the interior's own lights (candles,
 *   lamps, braziers)
 * @window_rgb: (array fixed-size=3): the light each window lets in
 * @window_radius: its reach (metres)
 * @windows: whether the windows light the room
 *
 * The interior lighting rules' answer (lf_interior_lighting_rules()).
 */
typedef struct {
	gfloat   ambient[3];
	gfloat   candle_scale;
	gfloat   window_rgb[3];
	gfloat   window_radius;
	gboolean windows;
} LfInteriorLight;

/**
 * lf_interior_lighting_rules:
 * @mode: `video.interior-lighting`
 * @classic_ambient: (array fixed-size=3): the classic ambient of the
 *   interior now (its day or night level)
 * @daylight: the world's daylight scale (0 night .. 1 noon)
 * @sunlight: the weather's share of the sun (0 .. 1)
 * @out: (out caller-allocates): the rules' lighting
 *
 * Classic: @classic_ambient, candles at 1, no window light.  Daylight:
 * the day's strength d = @daylight x @sunlight; the windows let in a
 * warm white light of 1.25 d reaching 7 metres, the ambient moves from
 * 0.8 x @classic_ambient (darker corners, the candles carry the room at
 * night) toward a daylit 0.42 grey by d, and the candles burn at 1 -
 * 0.55 d (daylight dominates them; full at night).  Pure.
 */
void
lf_interior_lighting_rules(
	LfInteriorLighting  mode,
	const gfloat       *classic_ambient,
	gfloat              daylight,
	gfloat              sunlight,
	LfInteriorLight    *out
);

G_END_DECLS

#endif /* LF_RENDER_QUALITY_H */
